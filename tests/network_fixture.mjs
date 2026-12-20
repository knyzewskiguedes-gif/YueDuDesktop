import http from 'node:http';
import {gzipSync} from 'node:zlib';
import {spawn} from 'node:child_process';
let backup='';const counts=new Map();
const server=http.createServer(async(req,res)=>{
  const url=new URL(req.url,'http://localhost');counts.set(url.pathname,(counts.get(url.pathname)||0)+1);
  const send=(text,type='text/html; charset=utf-8',gzip=false)=>{res.setHeader('Content-Type',type);if(gzip){res.setHeader('Content-Encoding','gzip');res.end(gzipSync(Buffer.from(text)));}else res.end(text);};
  if(url.pathname==='/stats')return send(JSON.stringify({count:counts.get(url.searchParams.get('path'))||0}),'application/json');
  if(url.pathname.startsWith('/preload/')||url.pathname.startsWith('/preload-other/'))return setTimeout(()=>send('<div class="content">预加载正文 '+url.pathname+'</div>'),80);
  if(url.pathname==='/search'){
    if(!['测试','测试书籍'].includes(url.searchParams.get('q'))){res.writeHead(400);res.end('Incorrect encoded keyword');return;}
    return send('<html><body><div class="book"><a href="/book">测试书籍</a><span class="author">作者</span></div></body></html>','text/html; charset=utf-8',true);
  }
  if(url.pathname==='/sources')return send(JSON.stringify([{bookSourceName:'Remote fixture',bookSourceUrl:'http://'+req.headers.host,searchUrl:'/search?q={{key}}',ruleSearch:{bookList:'.book',name:'a@text',bookUrl:'a@href'},ruleBookInfo:{tocUrl:'.toc@href'},ruleToc:{chapterList:'.chapters a',chapterName:'text',chapterUrl:'href',nextTocUrl:'.next@href'},ruleContent:{content:'.content@text'}}]),'application/json');
  if(url.pathname==='/slow')return setTimeout(()=>send('<div class="book"><a href="/book">Slow</a></div>'),800);
  if(url.pathname==='/gbk'){
    const chunks=[];for await(const chunk of req)chunks.push(chunk);const body=Buffer.concat(chunks).toString('ascii');
    if(req.method!=='POST'||body!=='q=%B2%E2%CA%D4'||!req.headers['content-type']?.startsWith('application/x-www-form-urlencoded')){res.writeHead(400);res.end('Invalid GBK form: '+body);return;}
    return send('<div class="book"><a href="/book">GBK测试</a></div>');
  }
  if(url.pathname==='/search-duplicate')return send('<div class="book"><a href="/book"><img src="cover.png"></a><h4><a href="/book">测试书籍</a></h4></div>');
  if(url.pathname==='/search-alt')return send('<div class="book"><a href="/book-alt">测试书籍</a><span class="author">作者</span></div>');
  if(url.pathname==='/book-alt')return send('<a class="toc" href="/toc-alt">目录</a>');
  if(url.pathname==='/toc-alt')return send('<div class="chapters"><a href="/chapter-alt/0">序章</a><a href="/chapter-alt/1">第一章</a><a href="/chapter-alt/2">第二章</a></div>');
  if(url.pathname.startsWith('/chapter-alt/'))return send('<div class="content">备用正文</div>');
  if(url.pathname==='/chapter-links')return send('<div class="content">当前章</div><a href="/chapter/2">下一章</a>');
  if(url.pathname==='/book')return send('<a class="toc" href="/toc">目录</a>');
  if(url.pathname==='/api/search'){
    const chunks=[];for await(const chunk of req)chunks.push(chunk);const body=new URLSearchParams(Buffer.concat(chunks).toString());
    if(req.method!=='POST'||body.get('q')!=='测试'||body.get('page')!=='2'||req.headers['x-test']!=='yes'||req.headers['x-source']!=='fixture'){res.writeHead(400);res.end('Invalid POST template or headers');return;}
    return send(JSON.stringify({items:[{name:'JSON书籍',author:'JSON作者',url:'/book'}]}),'application/json');
  }
  if(url.pathname==='/toc')return send('<div class="chapters"><a href="/chapter/1">第一章</a></div><a class="next" href="/toc2">下一页</a>');
  if(url.pathname==='/toc2')return send('<div class="chapters"><a href="/chapter/2">第二章</a></div>');
  if(url.pathname==='/chapter/1')return send('<div class="content"><p>第一段</p></div><a class="next" href="/chapter/1/2">下一页</a>');
  if(url.pathname==='/chapter/1/2')return send('<div class="content"><p>第二段</p></div>');
  if(url.pathname==='/chapter/2')return send('<div class="content">终章</div>');
  if(url.pathname==='/rss')return send('<?xml version="1.0"?><rss version="2.0"><channel><item><title>订阅文章</title><link>/article</link><description><![CDATA[<p>订阅正文</p>]]></description></item></channel></rss>','application/rss+xml');
  if(url.pathname==='/atom')return send('<?xml version="1.0"?><feed xmlns="http://www.w3.org/2005/Atom"><entry><title>Atom</title><link rel="alternate" href="/article"/><content type="html">&lt;p&gt;Atom body&lt;/p&gt;</content></entry></feed>','application/atom+xml');
  if(url.pathname==='/backup'){
    if(req.headers.authorization!=='Basic '+Buffer.from('reader:password').toString('base64')){res.writeHead(401,{'WWW-Authenticate':'Basic realm="fixture"'});res.end();return;}
    if(req.method==='PUT'){const chunks=[];for await(const chunk of req)chunks.push(chunk);backup=Buffer.concat(chunks).toString();res.writeHead(201);res.end();return;}
    return send(backup,'application/json');
  }
  res.writeHead(404);res.end('Not found');
});
await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
const base=`http://127.0.0.1:${server.address().port}`;
const executable=process.argv[2]||'build/features_tests.exe';
const child=spawn(executable,[base],{stdio:'inherit'});
const timeout=setTimeout(()=>{child.kill();console.error('Fixture test timed out');},90000);
child.on('error',err=>{console.error(err);clearTimeout(timeout);server.close();process.exitCode=1;});
child.on('exit',code=>{clearTimeout(timeout);server.close();process.exitCode=code??1;});
