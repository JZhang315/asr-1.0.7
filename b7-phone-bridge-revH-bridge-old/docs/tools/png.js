// SVG -> PNG for the documents. NODE_PATH must contain "sharp".
const fs=require('fs'),path=require('path'),sharp=require('sharp');const d=path.join(__dirname,'..','diagrams');
(async()=>{for(const f of fs.readdirSync(d).filter(f=>f.endsWith('.svg'))) await sharp(path.join(d,f),{density:144}).resize({width:2000}).png({palette:true}).toFile(path.join(d,f.replace('.svg','.png')));console.log('png ok')})();
