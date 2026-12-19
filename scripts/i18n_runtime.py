"""Read the shared, checked UI catalogs for bootstrap and Native Messaging feedback."""
import json,os,re
from functools import lru_cache
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SUPPORTED=('zh-Hans','zh-Hant','en','ja','ko','es','fr','de','ru')
_active=None
def resolve_locale(value):
 value=str(value or 'zh-Hans').replace('_','-');lower=value.lower()
 if lower.startswith('zh'):return 'zh-Hant' if any(x in lower for x in ('hant','-tw','-hk','-mo')) else 'zh-Hans'
 base=lower.split('-')[0];return base if base in SUPPORTED else 'en'
def set_locale(value):
 global _active
 _active=resolve_locale(value)
def locale():
 if _active:return _active
 if os.environ.get('FOLDERA_UI_LANGUAGE'):return resolve_locale(os.environ['FOLDERA_UI_LANGUAGE'])
 base=Path(os.environ.get('FOLDERA_DATA_DIR') or Path(os.environ.get('APPDATA',str(Path.home()/'AppData/Roaming')))/'Foldera')
 try:
  group=''
  for line in (base/'settings.ini').read_text(encoding='utf-8-sig').splitlines():
   if line.startswith('['):group=line.strip('[]')
   elif group=='ui' and line.startswith('language='):return resolve_locale(line.partition('=')[2].strip())
 except OSError:pass
 return 'zh-Hans'
@lru_cache(maxsize=9)
def catalog(code):return json.loads((ROOT/'cpp/resources/i18n'/(code+'.json')).read_text(encoding='utf-8'))
def text(key,*args):
 value=catalog(locale()).get(key,catalog('en').get(key,'['+key+']'))
 if isinstance(value,dict):value=value['other']
 return re.sub(r'%([1-9]\d*)',lambda m:str(args[int(m[1])-1]) if int(m[1])<=len(args) else m[0],value)
