"""Snapshot clipboard links and import images on the existing file-task worker."""
import hashlib
from html.parser import HTMLParser
from io import BytesIO
import json
import os
from pathlib import Path
import re
import time
from urllib.error import HTTPError, URLError
from urllib.parse import unquote, urlsplit
from urllib.request import Request, urlopen
import uuid
import xml.etree.ElementTree as ET

from PIL import Image
from PySide6.QtCore import QBuffer,QIODevice,QUrl

from .config import kind_for
from .operations import TaskCancelled,undo_import
from .scanner import image_metadata

DOWNLOAD_LIMIT=32*1024*1024


class ImageLinks(HTMLParser):
    def __init__(self):
        super().__init__();self.urls=[]
    def handle_starttag(self,tag,attributes):
        if tag.lower()=='img':
            values=dict(attributes)
            if values.get('src'):self.urls.append(values['src'])


def clipboard_links(mime):
    values=[url.toString() for url in mime.urls() if url.scheme().lower() in {'http','https'}] if mime.hasUrls() else []
    if mime.hasHtml():
        parser=ImageLinks();parser.feed(mime.html());values.extend(parser.urls)
    if mime.hasText():
        text=re.sub(r'[,;](?=https?://)','\n',mime.text(),flags=re.I)
        values.extend(match.rstrip('.,;。；，)]}）】') for match in re.findall(r'https?://[^\s<>"\x27\u3000，；]+',text,re.I))
    result=[]
    for value in values:
        try:
            parsed=urlsplit(value)
            if parsed.scheme.lower() in {'http','https'} and parsed.hostname and value not in result:result.append(value)
        except ValueError:continue
    return result


def download_image(url,cancel):
    url=bytes(QUrl(url).toEncoded()).decode('ascii')
    headers={'User-Agent':'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/130.0.0.0 Safari/537.36'}
    parsed=urlsplit(url)
    if parsed.scheme not in {'http','https'}:raise ValueError('不支持的图片链接')
    headers['Referer']=f'{parsed.scheme}://{parsed.netloc}/'
    try:
        with urlopen(Request(url,headers=headers),timeout=15) as response:
            if int(response.headers.get('Content-Length','0'))>DOWNLOAD_LIMIT:raise ValueError('图片超过 32 MB')
            content=bytearray()
            while True:
                if cancel():raise TaskCancelled()
                block=response.read(min(256*1024,DOWNLOAD_LIMIT+1-len(content)))
                if not block:break
                content.extend(block)
                if len(content)>DOWNLOAD_LIMIT:raise ValueError('图片超过 32 MB')
    except HTTPError as error:raise ValueError(f'图片下载失败（HTTP {error.code}）') from error
    except URLError as error:raise ValueError('无法连接图片地址：'+str(error.reason)) from error
    if not content:raise ValueError('图片内容为空')
    return bytes(content)


def image_extension(content):
    try:
        with Image.open(BytesIO(content)) as image:
            extension={'JPEG':'jpg','PNG':'png','GIF':'gif','WEBP':'webp','AVIF':'avif',
                       'BMP':'bmp','TIFF':'tiff','ICO':'ico','TGA':'tga','DDS':'dds'}.get(image.format)
            image.verify()
            if extension:return extension
    except (OSError,ValueError,SyntaxError,Image.DecompressionBombError):pass
    if b'<!DOCTYPE' not in content.upper() and b'<!ENTITY' not in content.upper():
        try:
            image=ET.fromstring(content)
            if image.tag in {'svg','{http://www.w3.org/2000/svg}svg'}:return 'svg'
        except ET.ParseError:pass
    raise ValueError('链接返回的不是有效图片，可能需要登录或禁止下载')


def image_name(item):
    name=item.get('name','')
    if not name:
        name=Path(unquote(urlsplit(item.get('url','')).path)).name
        name=re.sub(r'\.(png|jpe?g|gif|webp|avif|bmp|tiff?|ico|svg|tga|dds)$','',name,flags=re.I)
    name=re.sub(r'[<>:"/\\|?*\x00-\x1f]','_',name)[:100].strip(' .') or '网页图片'
    if re.match(r'^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)',name,re.I):name='图片_'+name
    return name


def index_image(catalog,path,root_id,base,source):
    stat=path.stat();relative=path.relative_to(base).as_posix();kind=kind_for(path.suffix)
    key=hashlib.sha256(f'{root_id}/{relative}/{stat.st_mtime_ns}/{stat.st_size}'.encode()).hexdigest()+'.webp'
    width,height,palette,thumb=image_metadata(path,catalog.data_dir/'thumbs'/key,kind)
    rgb=tuple(int(palette[0][i:i+2],16) for i in (1,3,5)) if palette else (-1,-1,-1)
    values=(root_id,relative,path.name,path.suffix[1:].lower(),kind,stat.st_size,stat.st_mtime_ns,
            time.time(),width,height,json.dumps(palette),*rgb,thumb,f'{stat.st_dev}:{stat.st_ino}',source)
    with catalog.db:
        catalog.db.execute('''INSERT INTO assets(root_id,rel_path,name,ext,kind,size,mtime_ns,added,
            width,height,palette,red,green,blue,thumb,identity,source) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
            ON CONFLICT(root_id,rel_path) DO UPDATE SET source=excluded.source''',values)


def import_clipboard_images(catalog,items,target,root_id):
    library=next((root for root in catalog.roots(include_archived=True) if root['id']==root_id),None)
    if not library:raise ValueError('目标素材库已移除')
    base=Path(library['path']).resolve();target=Path(target).resolve()
    def check_target():
        if not target.is_dir() or not target.resolve().is_relative_to(base):
            raise ValueError('当前文件夹暂时无法写入，请检查素材库位置。')
    check_target()
    result={'count':0,'files':[],'directories':[],'errors':[],'root_id':root_id,'target':str(target)}
    cancel=getattr(catalog,'cancel_requested',lambda:False)
    report=getattr(catalog,'report_progress',lambda text:None)
    try:
        for number,item in enumerate(items,1):
            if cancel():raise TaskCancelled()
            report(f'正在粘贴图片 {number} / {len(items)}')
            temporary=None;saved=None
            try:
                if 'image' in item:
                    buffer=QBuffer();buffer.open(QIODevice.OpenModeFlag.WriteOnly)
                    if not item['image'].save(buffer,'PNG'):raise ValueError('剪贴板图片无法保存')
                    content=bytes(buffer.data());buffer.close();extension='png'
                else:
                    content=download_image(item['url'],cancel);extension=image_extension(content)
                if cancel():raise TaskCancelled()
                check_target()
                temporary=target/('.foldera-paste-'+uuid.uuid4().hex+'.tmp')
                with temporary.open('xb') as stream:stream.write(content)
                stem=image_name(item)
                for suffix in range(1,10000):
                    path=target/(stem+('' if suffix==1 else f' ({suffix})')+'.'+extension)
                    try:
                        # Windows rename never overwrites; link is exclusive on other platforms.
                        if os.name=='nt':temporary.rename(path)
                        else:os.link(temporary,path)
                        saved=path;break
                    except FileExistsError:continue
                else:raise ValueError('同名图片过多，请更换文件夹')
                stat=saved.stat()
                entry={'path':str(saved),'size':stat.st_size,'mtime_ns':stat.st_mtime_ns}
                index_image(catalog,saved,root_id,base,item.get('url',''))
                result['files'].append(entry);result['count']+=1
            except TaskCancelled:
                if saved:saved.unlink(missing_ok=True)
                raise
            except Exception as error:
                if saved:saved.unlink(missing_ok=True)
                result['errors'].append({'url':item.get('url',''),'error':str(error)})
            finally:
                if temporary:temporary.unlink(missing_ok=True)
        if cancel():raise TaskCancelled()
    except TaskCancelled:
        undo_import(catalog,result)
        raise
    return result
