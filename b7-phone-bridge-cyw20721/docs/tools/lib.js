// Small helpers for the Word documents: one look for all of them.
const fs=require('fs'),path=require('path');
const {Document,Packer,Paragraph,TextRun,Table,TableRow,TableCell,WidthType,ShadingType,AlignmentType,HeadingLevel,LevelFormat,ImageRun,Header,Footer,PageNumber,BorderStyle,TabStopType,VerticalAlign,ExternalHyperlink,Bookmark,InternalHyperlink}=require('docx');
const F='Arial',INK='1B2B2A',MUT='5A6B69',SAFE='0F766E',LINE='C2410C',W=9638; // A4 with 2 cm margins
const DOCS=path.join(__dirname,'..');
// text with **bold**, `code` and [text](url)
function runs(t,o={}){const out=[];for(const p of String(t).split(/(\*\*[^*]+\*\*|`[^`]+`|\[[^\]]+\]\([^)]+\))/)){if(!p)continue;let m;
 if(p.startsWith('**'))out.push(new TextRun({text:p.slice(2,-2),bold:true,...o}));else if(p.startsWith('`'))out.push(new TextRun({text:p.slice(1,-1),font:'Courier New',...o,size:(o.size||22)-2}));
 else if(m=p.match(/^\[([^\]]+)\]\(([^)]+)\)$/))out.push(new ExternalHyperlink({link:m[2],children:[new TextRun({text:m[1],color:SAFE,underline:{},...o})]}));else out.push(new TextRun({text:p,...o}));}return out;}
let toc=[],nbm=0;
const H1=t=>{const id='s'+(++nbm);toc.push([t,id]);return new Paragraph({heading:HeadingLevel.HEADING_1,keepNext:true,children:[new Bookmark({id,children:[new TextRun(t)]})]});};
const H2=t=>new Paragraph({heading:HeadingLevel.HEADING_2,keepNext:true,children:[new TextRun(t)]});
const P=(t,o={})=>new Paragraph({spacing:{after:120,line:276},children:runs(t),...o});
const UL=a=>a.map(t=>new Paragraph({numbering:{reference:'b',level:0},spacing:{after:60,line:264},children:runs(t)}));
let nn=0;const OL=a=>{const r='n'+(nn=nn%40+1);return a.map(t=>new Paragraph({numbering:{reference:r,level:0},spacing:{after:80,line:264},children:runs(t)}));};
const CODE=t=>t.split('\n').map((l,i,a)=>new Paragraph({shading:{type:ShadingType.CLEAR,fill:'F3F6F5'},spacing:{before:i?0:60,after:i==a.length-1?160:0},indent:{left:120},keepNext:i<a.length-1,children:[new TextRun({text:l||' ',font:'Courier New',size:18})]}));
const bd=c=>({style:BorderStyle.SINGLE,size:4,color:c});
const cell=(t,w,o={})=>new TableCell({width:{size:w,type:WidthType.DXA},margins:{top:60,bottom:60,left:100,right:100},verticalAlign:VerticalAlign.CENTER,shading:o.fill?{type:ShadingType.CLEAR,fill:o.fill}:undefined,borders:{top:bd('D5DEDC'),bottom:bd('D5DEDC'),left:bd('D5DEDC'),right:bd('D5DEDC')},children:String(t).split('\n').map(l=>new Paragraph({spacing:{after:0},keepNext:o.kn,children:runs(l,{size:o.size||19,...(o.run||{})})}))});
// widths in parts; first row = header
function T(widths,rows,o={}){const s=widths.reduce((a,b)=>a+b,0),w=widths.map(x=>Math.floor(x*W/s));w[w.length-1]+=W-w.reduce((a,b)=>a+b,0);
 return [new Table({width:{size:W,type:WidthType.DXA},columnWidths:w,rows:rows.map((r,i)=>new TableRow({tableHeader:i==0,cantSplit:true,height:o.h&&i?{value:o.h,rule:'atLeast'}:undefined,children:r.map((c,j)=>cell(c,w[j],i==0?{fill:SAFE,kn:true,run:{bold:true,color:'FFFFFF'}}:{fill:i%2?'FFFFFF':'F7FAF9',size:o.size,kn:i<rows.length-1&&rows.length<12}))}))}),new Paragraph({spacing:{after:120},children:[]})];}
function NOTE(kind,t){const c=kind=='danger'?LINE:SAFE,f=kind=='danger'?'FDEFE6':'E6F4F1',h={danger:'DANGER',status:'STATUS',note:'NOTE'}[kind];
 return [new Paragraph({spacing:{before:0,after:60,line:120},children:[]}),new Table({width:{size:W,type:WidthType.DXA},columnWidths:[W],rows:[new TableRow({cantSplit:true,children:[new TableCell({width:{size:W,type:WidthType.DXA},margins:{top:110,bottom:110,left:180,right:180},shading:{type:ShadingType.CLEAR,fill:f},borders:{top:bd(c),bottom:bd(c),left:bd(c),right:bd(c)},children:[].concat(t).map((x,i)=>new Paragraph({spacing:{after:40},children:[...(i?[]:[new TextRun({text:h+'  ',bold:true,color:c})]),...runs(x)]}))})]})]}),new Paragraph({spacing:{after:120},children:[]})];}
function IMG(name,cm,cap){const f=path.join(DOCS,'diagrams',name+'.png'),b=fs.readFileSync(f),w=b.readUInt32BE(16),h=b.readUInt32BE(20),px=cm*37.8;
 return [new Paragraph({alignment:AlignmentType.CENTER,keepNext:!!cap,spacing:{before:120,after:cap?60:160},children:[new ImageRun({type:'png',data:b,transformation:{width:Math.round(px),height:Math.round(px*h/w)},altText:{name,title:cap||name,description:cap||name}})]}),...(cap?[new Paragraph({alignment:AlignmentType.CENTER,spacing:{after:200},children:[new TextRun({text:cap,italics:true,size:18,color:MUT})]})]:[])];}
async function make(file,title,sub,body,o={}){toc=o.keepToc?toc:toc;const flat=body.flat(9);
 const head=[new Paragraph({heading:HeadingLevel.TITLE,children:[new TextRun(title)]}),new Paragraph({spacing:{after:200},children:[new TextRun({text:sub,color:MUT,size:22})]})];
 const cont=o.toc?[new Paragraph({spacing:{before:160,after:80},children:[new TextRun({text:'Contents',bold:true,size:24,color:SAFE})]}),...toc.map(([t,id])=>new Paragraph({spacing:{after:30},children:[new InternalHyperlink({anchor:id,children:[new TextRun({text:t,size:21})]})]})),new Paragraph({spacing:{after:160},children:[]})]:[];
 const hs=(size,color,before,after)=>({run:{font:F,size,bold:true,color},paragraph:{spacing:{before,after},keepNext:true}});
 const doc=new Document({creator:'B7 Phone Bridge project',title,description:sub,styles:{default:{document:{run:{font:F,size:22,color:INK}},title:hs(52,SAFE,0,60),heading1:hs(32,SAFE,320,120),heading2:hs(25,INK,220,90)}},
  numbering:{config:[{reference:'b',levels:[{level:0,format:LevelFormat.BULLET,text:'\u2022',alignment:AlignmentType.LEFT,style:{paragraph:{indent:{left:440,hanging:260}}}}]},...Array.from({length:40},(_,i)=>({reference:'n'+(i+1),levels:[{level:0,format:LevelFormat.DECIMAL,text:'%1.',alignment:AlignmentType.LEFT,style:{paragraph:{indent:{left:520,hanging:380}}}}]}))]},
  sections:[{properties:{page:{size:{width:11906,height:16838},margin:{top:1134,bottom:1134,left:1134,right:1134}}},
   footers:{default:new Footer({children:[new Paragraph({tabStops:[{type:TabStopType.RIGHT,position:W}],children:[new TextRun({text:title+'  |  CYW20721 Rev A, 2026-12-25',size:17,color:MUT}),new TextRun({children:['\tPage ',PageNumber.CURRENT,' of ',PageNumber.TOTAL_PAGES],size:17,color:MUT})]})]})},
   children:[...head,...(o.lead||[]).flat(9),...cont,...flat]}]});
 fs.writeFileSync(path.join(DOCS,file+'.docx'),await Packer.toBuffer(doc));toc=[];nbm=0;nn=0;console.log(file);}
module.exports={H1,H2,P,UL,OL,CODE,T,NOTE,IMG,make};
