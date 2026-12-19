"""Fail builds for missing/invalid translations, unregistered UI text, or stale generated resources."""
import collections,json,re,sys,io,tokenize,ast
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];DATA=ROOT/'cpp/resources/i18n'
EXPECTED=['zh-Hans','zh-Hant','en','ja','ko','es','fr','de','ru']
TOKEN=re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|\'(?:\\.|[^\'\\])*\'|"(?:\\.|[^"\\])*"')
CJK=re.compile(r'[\u3400-\u9fff\u3000-\u303f\uff01-\uff5e]')
PLACEHOLDER=re.compile(r'%L?\d+|%n')
def unique(pairs):
 result={}
 for key,value in pairs:
  if key in result:raise ValueError('Duplicate key: '+key)
  result[key]=value
 return result
def load(path):return json.loads(path.read_text(encoding='utf-8'),object_pairs_hook=unique)
def forms(value):return list(value.values()) if isinstance(value,dict) else [value]
def check(generated=True):
 errors=[]
 try:
  source=load(DATA/'source.json');messages=source['messages']
  if source['locales']!=EXPECTED:errors.append('Supported languages must be exactly '+', '.join(EXPECTED))
  for code in EXPECTED:
   table=load(DATA/(code+'.json'))
   for key in sorted(messages.keys()-table.keys()):errors.append(f'{code}: missing {key}')
   for key in sorted(table.keys()-messages.keys()):errors.append(f'{code}: unknown {key}')
   for key,entry in messages.items():
    if key not in table:continue
    if not re.fullmatch(r'[a-z][a-z0-9_.-]+',key):errors.append('Invalid stable ID: '+key)
    value=table[key];required=collections.Counter(PLACEHOLDER.findall(entry['source']))
    if entry.get('plural'):
     cats={'other'} if code in ('zh-Hans','zh-Hant','ja','ko') else {'one','few','many','other'} if code=='ru' else {'one','other'}
     if not isinstance(value,dict) or not cats.issubset(value):errors.append(f'{code}/{key}: missing plural forms {cats}')
    for text in forms(value):
     if not isinstance(text,str) or not text.strip():errors.append(f'{code}/{key}: empty/non-string translation');continue
     if collections.Counter(PLACEHOLDER.findall(text))!=required:errors.append(f'{code}/{key}: placeholder mismatch')
     if re.search(r'ZXQARG|QXXXARG|QXZ',text,re.I):errors.append(f'{code}/{key}: damaged translation token')
     if entry.get('structure')=='file_filter':
      if re.findall(r'\(\*[^)]+\)',text)!=re.findall(r'\(\*[^)]+\)',entry['source']) or text.count(';;')!=entry['source'].count(';;'):errors.append(f'{code}/{key}: file filter syntax changed')
     if entry.get('structure')=='csv_header' and (len(text.rstrip('\r\n').split(','))!=11 or not text.endswith('\r\n')):errors.append(f'{code}/{key}: CSV header syntax changed')
     if '<' in entry['source']:
      tags=lambda s:re.findall(r'</?([a-zA-Z][\w-]*)\b',s)
      if tags(text)!=tags(entry['source']):errors.append(f'{code}/{key}: HTML structure mismatch')
     source_urls=[u.rstrip('。，；,.') for u in re.findall(r'https?://[^\s<>"\x27]+',entry['source'])]
     if any(url not in text for url in source_urls):errors.append(f'{code}/{key}: URL changed')
  glossary=load(DATA/'glossary.json')
  for term in glossary['terms']:
   for key,entry in messages.items():
    if entry['source']!=term['source']:continue
    for code in EXPECTED:
     if load(DATA/(code+'.json')).get(key)!=term['translations'][code]:errors.append(f'{code}/{key}: glossary mismatch')
  allowed={(v['path'],v['source']) for v in load(DATA/'non_ui_literals.json')}
  english_allowed={(v['path'],v['source']) for v in load(DATA/'technical_literals.json')}
  used=set()
  sinks=re.compile(r'\b(?:setText|setWindowTitle|setPlaceholderText|setAccessibleName|setAccessibleDescription|setToolTip|Theme::button|new\s+QLabel|new\s+WindowHeader|new\s+PanelWindow|addAction|addRow|addItem|notice|info)\s*\(\s*(?:QStringLiteral\s*\(\s*)?("(?:\\.|[^"\\])*")')
  for path in sorted((ROOT/'cpp/src').glob('*')):
   if path.suffix not in ('.cpp','.h'):continue
   code=path.read_text(encoding='utf-8');relative=path.relative_to(ROOT).as_posix()
   used.update(re.findall(r'"((?:ui|error|settings|task|selection|ai|browser)\.[a-zA-Z0-9_.-]+)"',code))
   used.update(re.findall(r'I18n::(?:text|plural)\(\s*"([^"]+)"',code))
   for match in TOKEN.finditer(code):
    raw=match.group()
    if not raw.startswith('"') or not CJK.search(raw):continue
    try:value=json.loads(raw)
    except ValueError:continue
    if (relative,value) not in allowed:errors.append(f'{relative}:{code.count(chr(10),0,match.start())+1}: unregistered literal {value[:60]!r}')
   clean=TOKEN.sub(lambda m:' '*len(m[0]) if m[0].startswith(('//','/*')) else m[0],code)
   for match in sinks.finditer(clean):
    try:value=json.loads(match[1])
    except ValueError:continue
    if re.search('[A-Za-z]{2,}',value) and (relative,value) not in english_allowed:errors.append(f'{relative}: unregistered English UI literal {value!r}')
   if re.search(r'(?:contains|startsWith|endsWith)\(\s*(?:Foldera::)?I18n::text',clean):errors.append(relative+': business logic must not match translated text')
  for path in (ROOT/'chrome-extension').glob('*'):
   if path.suffix not in ('.js','.html') or path.name=='i18n.js':continue
   code=path.read_text(encoding='utf-8');used.update(re.findall(r'RipoI18n\.(?:text|plural)\([\'\"]([^\'\"]+)',code));used.update(re.findall(r'data-i18n=[\'\"]([^\'\"]+)',code))
   if CJK.search(code):errors.append(str(path.relative_to(ROOT))+': unregistered browser text')
  for path in (ROOT/'scripts').glob('*.py'):
   if path.name in ('check_i18n.py','generate_i18n.py'):continue
   used.update(re.findall(r'(?:i18n_text|i18n_plural)\([\'\"]([^\'\"]+)',path.read_text(encoding='utf-8')))
  for path in (ROOT/'chrome-extension/native').glob('*.py'):
   used.update(re.findall(r'(?:i18n_text|i18n_plural)\([\'\"]([^\'\"]+)',path.read_text(encoding='utf-8')))
  used.update(re.findall(r'i18n_text\([\'\"]([^\'\"]+)',(ROOT/'launch.py').read_text(encoding='utf-8')))
  for relative in ['launch.py','scripts/run_cpp.py','scripts/browser_support.py','chrome-extension/native/native_host.py']:
   code=(ROOT/relative).read_text(encoding='utf-8')
   for token in tokenize.generate_tokens(io.StringIO(code).readline):
    if token.type!=tokenize.STRING:continue
    try:value=ast.literal_eval(token.string)
    except (ValueError,SyntaxError):value=token.string
    if isinstance(value,str) and CJK.search(value) and (relative,value) not in allowed:errors.append(f'{relative}:{token.start[0]}: unregistered Python literal')
  for key in sorted(used-messages.keys()):errors.append('Unknown source ID: '+key)
  if generated:
   try:
    from .generate_i18n import artifacts
   except ImportError:from generate_i18n import artifacts
   for path,content in artifacts().items():
    if not path.exists() or path.read_text(encoding='utf-8')!=content:errors.append('Stale generated language resource: '+str(path.relative_to(ROOT)))
 except (ValueError,OSError,KeyError,TypeError) as exc:errors.append(str(exc))
 return errors
if __name__=='__main__':
 issues=check()
 if issues:
  print('\n'.join(issues));print(f'Language check failed: {len(issues)} issue(s). See design/I18N.md.');raise SystemExit(1)
 print('Language catalogs, parameters, UI text registration and generated resources passed.')
