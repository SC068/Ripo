const assert=require('node:assert/strict');
const fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
const {test}=require('node:test');
const context=vm.createContext({URL,RipoI18n:{text:id=>id}});
vm.runInContext(fs.readFileSync(path.join(__dirname,'../chrome-extension/xiaohongshu.js'),'utf8'),context);
const xhs=context.folderaXhs,id='67201234567890abcdef1234',source='https://www.xiaohongshu.com/explore/'+id+'?xsec_token=note-token&xsec_source=pc_feed';
const noteState=note=>({note:{noteDetailMap:{[id]:{note:{noteId:id,...note}}}}});
const html=note=>'<script>window.__INITIAL_STATE__='+JSON.stringify(noteState(note))+'</script>';
test('note URLs preserve access tokens and normalize desktop, mobile and short links',()=>{
 assert.equal(xhs.link(source+'&tracking=discard'),source);
 assert.equal(xhs.link(source.replace('/explore/','/discovery/item/')),source);
 assert.equal(xhs.link('http://xhslink.com/o/abc123'),'https://xhslink.com/o/abc123');
 for(const url of ['https://xiaohongshu.com.evil.test/explore/'+id,'https://user@www.xiaohongshu.com/explore/'+id,'https://www.xiaohongshu.com/user/profile/'+id,'https://www.xiaohongshu.com:8443/explore/'+id])assert.equal(xhs.link(url),'');
});
test('profile note URLs identify the note rather than its author and preserve access parameters',async()=>{
 const author='6668065f0000000007007433';
 for(const [noteId,token] of [['6aec3dee000000001a03398d','ABqIYROizEyrysmbzlYaya69q3dbtA91bfm-UNgOE0KEQ='],['689c0f10000000001d01f0ad','ABph25yq8ufDba0txHLeyRttQPHTZtlbgrlG8RNxMIG1E=']]){
  const url=`https://www.xiaohongshu.com/user/profile/${author}/${noteId}?xsec_token=${token}&xsec_source=pc_user`;
  const normalized=new URL(xhs.link(url));
  assert.equal(normalized.pathname,'/explore/'+noteId);assert.equal(normalized.searchParams.get('xsec_token'),token);assert.equal(normalized.searchParams.get('xsec_source'),'pc_user');
  assert.equal(xhs.id(url),noteId);assert.equal(xhs.id(normalized.href),noteId);
  const state={note:{noteDetailMap:{[noteId]:{note:{noteId,type:'normal',title:'Profile note',imageList:[{urlDefault:'https://sns-img-bd.xhscdn.com/first.jpg'}]}}}}};
  const result=await xhs.resolve(url,async requested=>{assert.equal(requested,normalized.href);return {url,html:'<script>window.__INITIAL_STATE__='+JSON.stringify(state)+'</script>'};});
  assert.equal(result.noteId,noteId);assert.equal(result.source,normalized.href);
 }
 for(const value of [`https://www.xiaohongshu.com/user/profile/${author}`,`https://www.xiaohongshu.com/user/profile/bad/${id}`,`https://www.xiaohongshu.com/user/profile/${author}/${id}/extra`,`https://www.xiaohongshu.com.evil.test/user/profile/${author}/${id}`])assert.equal(xhs.link(value),'');
});
test('image group resolves only the first slide, excluding current, later and recommended images',()=>{
 const result=xhs.resolveHtml(html({type:'normal',title:'Gallery',imageList:[
  {urlDefault:'https://sns-img-bd.xhscdn.com/first.webp',infoList:[{imageScene:'WB_DFT',url:'https://sns-img-bd.xhscdn.com/first-large.webp'}]},
  {urlDefault:'https://sns-img-bd.xhscdn.com/second.webp'}]}),source);
 assert.equal(result.type,'image');assert.equal(result.urls.length,2);
 assert.ok(result.urls.every(url=>url.includes('first')));assert.ok(!JSON.stringify(result).includes('second'));
 const missing=noteState({type:'normal',imageList:[{}, {urlDefault:'https://sns-img-bd.xhscdn.com/second.webp'}]});
 assert.equal(xhs.resolveState(missing,source),null);
});
test('video notes select real streams and never use their cover image',()=>{
 const result=xhs.resolveHtml(html({type:'video',imageList:[{urlDefault:'https://sns-img-bd.xhscdn.com/cover.jpg'}],
 video:{media:{stream:{h264:[{masterUrl:'https://sns-video-bd.xhscdn.com/720.mp4',width:1280,height:720},
 {masterUrl:'http://sns-video-bd.xhscdn.com/1080.mp4',backupUrls:['https://sns-video-hw.xhscdn.com/1080.mp4'],width:1920,height:1080}]}}}}),source);
 assert.equal(result.type,'video');assert.equal(result.urls[0],'https://sns-video-bd.xhscdn.com/1080.mp4');
 assert.ok(!result.urls.some(url=>url.includes('cover')));assert.equal(result.coverUrl,'https://sns-img-bd.xhscdn.com/cover.jpg');assert.equal(result.urls.length,3);
 assert.equal(xhs.resolveHtml(html({type:'video',imageList:[{urlDefault:'https://sns-img-bd.xhscdn.com/cover.jpg'}]}),source),null);
});
test('state parsing handles undefined without modifying quoted text or executing scripts',()=>{
 const expected='undefined "}": tricky';
 const script='window.__INITIAL_STATE__='+JSON.stringify({value:'__UNDEFINED__',text:expected}).replace('"__UNDEFINED__"','undefined')+';throw Error("must not execute")';
 const value=xhs.parseState(script);
 assert.equal(value.value,null);assert.equal(value.text,expected);
 assert.equal(xhs.parseState('window.__INITIAL_STATE__=(()=>({malicious:1}))()'),null);
 assert.equal(xhs.resolveHtml('<script>window.__INITIAL_STATE__={"note":{"noteDetailMap":{}}}</script>',source),null);
 const mismatched=noteState({type:'normal',noteId:'ffffffffffffffffffffffff',imageList:[{urlDefault:'https://sns-img-bd.xhscdn.com/first.jpg'}]});
 assert.equal(xhs.resolveState(mismatched,source),null);
});
test('untrusted media cannot become a download or a fallback',()=>{
 for(const url of ['https://xhscdn.com.evil.test/a.jpg','https://user@xhscdn.com/a.mp4','file:///C:/secret','https://127.0.0.1/a.jpg','https://xhscdn.com:8443/a.jpg'])assert.equal(xhs.mediaUrl(url),'');
 assert.equal(xhs.resolveHtml(html({type:'normal',imageList:[{urlDefault:'https://evil.test/first.jpg'},{urlDefault:'https://sns-img-bd.xhscdn.com/second.jpg'}]}),source),null);
});
test('short links resolve only to a valid note; authentication pages are reported explicitly',async()=>{
 const result=await xhs.resolve('https://xhslink.com/o/abc',async()=>({url:source,html:html({type:'normal',imageList:[{urlDefault:'https://sns-img-bd.xhscdn.com/first.webp'}]})}));
 assert.equal(result.noteId,id);
 await assert.rejects(xhs.resolve(source,async()=>({url:'https://www.xiaohongshu.com/login',html:'login'})),/xhs.unavailable/);
 await assert.rejects(xhs.resolve(source,async()=>({url:source,html:'<html>verification required</html>'})),/xhs.unavailable/);
});

test('MAIN-world bridge reads a note hydrated after login from a Pinia store',()=>{
 const note={noteId:id,type:'video',title:'Hydrated',video:{media:{stream:{h264:[{masterUrl:'https://sns-video-bd.xhscdn.com/live.mp4'}]}}}};
 const pinia={state:{__v_isRef:true,value:{note:{noteDetailMap:{['dynamic-'+id]:{note:{__v_isRef:true,value:note}}}}}},_s:new Map()};
 let handler,posted;const window={addEventListener:(type,fn)=>{handler=fn;},postMessage:data=>{posted=data;}};
 const page=vm.createContext({window,location:{origin:'https://www.xiaohongshu.com'},document:{querySelectorAll:()=>[{__vue_app__:{_context:{provides:{[Symbol('pinia')]:pinia}}}}]}});
 vm.runInContext(fs.readFileSync(path.join(__dirname,'../chrome-extension/xiaohongshu-page.js'),'utf8'),page);
 handler({source:window,data:{type:'ripo-xhs-note-request',noteId:id,nonce:'request'}});
 assert.equal(posted.note.title,'Hydrated');assert.equal(posted.note.video.media.stream.h264[0].masterUrl,'https://sns-video-bd.xhscdn.com/live.mp4');
 const other=posted;handler({source:{},data:{type:'ripo-xhs-note-request',noteId:id,nonce:'other'}});assert.equal(posted,other);
});

test('current SSR collection literals cannot invalidate an otherwise valid note',()=>{
 const state=noteState({type:'normal',title:'First of twelve',imageList:Array.from({length:12},(_,i)=>({urlDefault:'https://sns-webpic-qc.xhscdn.com/slide-'+i+'.jpg'}))});
 state.AiNoteDetailStore={noteDetailMap:'COLLECTION_LITERAL'};
 const script='window.__INITIAL_STATE__='+JSON.stringify(state).replace('"COLLECTION_LITERAL"','new Map([])');
 const result=xhs.resolveHtml('<script>'+script+'</script>',source);
 assert.equal(result.title,'First of twelve');assert.equal(result.urls.length,1);assert.match(result.urls[0],/slide-0\.jpg$/);
 const data=xhs.parseState('window.__INITIAL_STATE__={"map":new Map([["first",{"value":undefined}]]),"set":new Set([1,2]),"literal":"new Map([])"}');
 assert.equal(data.map.get('first').value,null);assert.equal(data.set.size,2);assert.equal(data.literal,'new Map([])');
});
test('SSR collection parsing rejects executable constructors, expressions and prototype mutation',()=>{
 for(const expression of ['new Date()','new Map(fetch("https://evil.test"))','new Map([["x",(()=>1)()]])','new Set([alert(1)])','new Map([["x"]])','0+1'])
  assert.equal(xhs.parseState('window.__INITIAL_STATE__={"value":'+expression+'}'),null);
 const data=xhs.parseState('window.__INITIAL_STATE__={"__proto__":{"polluted":true},"text":"quote \\\" and } ]"}');
 assert.equal(data.__proto__.polluted,true);assert.equal(Object.getPrototypeOf(data),null);assert.equal({}.polluted,undefined);
 assert.equal(xhs.parseState('window.__INITIAL_STATE__={"deep":'+('['.repeat(140))+'0'+(']'.repeat(140))+'}'),null);
});

test('EF streams in mediaV2 select 1080p video with its highest bitrate audio track',()=>{
 const video={mediaV2:JSON.stringify({stream:{EF4:[{master_url:'http://sns-video-v6.xhscdn.com/720.mp4',width:960,height:720,format:'mp4',audio_bitrate:56000}],
  EF5:[{master_url:'http://sns-video-v6.xhscdn.com/1080.m4s',backup_urls:['https://sns-bak-v1.xhscdn.com/1080.m4s'],width:1440,height:1080,format:'fmp4'}]},
  audio_stream:{AAC:[{master_url:'http://sns-video-v6.xhscdn.com/low.m4a',audio_bitrate:98000},{master_url:'http://sns-video-v6.xhscdn.com/high.m4a',audio_bitrate:194000}]}})};
 const result=xhs.resolveHtml(html({type:'video',video}),source);
 assert.equal(result.type,'video');assert.match(result.urls[0],/1080\.m4s$/);assert.equal(result.urls.length,2);
 assert.deepEqual(Array.from(result.audioUrls),['https://sns-video-v6.xhscdn.com/high.m4a']);
});
test('camel-case EF progressive streams work without sidecars; missing audio falls back to complete video',()=>{
 const video={media:{stream:{EF4:[{masterUrl:'https://sns-video-v6.xhscdn.com/complete.mp4',width:960,height:720,format:'mp4'}],
  EF5:[{masterUrl:'https://sns-video-v6.xhscdn.com/silent.m4s',width:1440,height:1080,format:'fmp4'}]}}};
 for(const mediaV2 of [undefined,'invalid JSON']){
  const result=xhs.resolveState(noteState({type:'video',video:{...video,mediaV2}}),source);
  assert.match(result.urls[0],/complete\.mp4$/);assert.equal(result.audioUrls,undefined);
 }
 assert.equal(xhs.resolveState(noteState({type:'video',video:{media:{stream:{EF5:video.media.stream.EF5}}}}),source),null);
});
test('audio metadata is revalidated at the background boundary',async()=>{
 const current={type:'video',source,urls:['https://sns-video-v6.xhscdn.com/v.m4s'],audioUrls:['https://127.0.0.1/private']};let requests=0;
 const result=await xhs.resolve(source,async()=>{requests++;return {url:source,html:html({type:'video',video:{media:{stream:{EF4:[{masterUrl:'https://sns-video-v6.xhscdn.com/complete.mp4'}]}}}})};},current);
 assert.equal(requests,1);assert.equal(result.audioUrls,undefined);assert.match(result.urls[0],/complete\.mp4$/);
 const valid=await xhs.resolve(source,()=>{throw Error('No fetch expected')},{...current,audioUrls:['http://sns-video-v6.xhscdn.com/a.m4a']});
 assert.deepEqual(Array.from(valid.audioUrls),['https://sns-video-v6.xhscdn.com/a.m4a']);
});

 test('video cover file IDs resolve separately and current descriptors revalidate cover URLs',async()=>{
 const cover='https://sns-img-bd.xhscdn.com/frame/110/0/cover_0.webp';
 const result=xhs.resolveState(noteState({type:'video',video:{url:'https://sns-video-bd.xhscdn.com/video.mp4',image:{thumbnailFileid:'frame/110/0/cover_0.webp'}}}),source);
 assert.equal(result.coverUrl,cover);assert.ok(!result.urls.includes(cover));
 const clean=await xhs.resolve(source,()=>{throw Error('unexpected fetch');},{...result,coverUrl:'https://evil.test/cover.jpg'});
 assert.equal(clean.coverUrl,undefined);assert.equal(clean.type,'video');
 const valid=await xhs.resolve(source,()=>{throw Error('unexpected fetch');},result);assert.equal(valid.coverUrl,cover);
});
