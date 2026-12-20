import fs from 'node:fs';
for(const path of process.argv.slice(2)){
 const b=fs.readFileSync(path),pe=b.readUInt32LE(60),opt=pe+24,optionalSize=b.readUInt16LE(pe+20),sections=[];
 for(let i=0;i<b.readUInt16LE(pe+6);i++){const o=opt+optionalSize+40*i;sections.push({rva:b.readUInt32LE(o+12),size:Math.max(b.readUInt32LE(o+8),b.readUInt32LE(o+16)),raw:b.readUInt32LE(o+20)});}
 const offset=rva=>{const s=sections.find(s=>rva>=s.rva&&rva<s.rva+s.size);if(!s)throw new Error('RVA outside section');return s.raw+rva-s.rva;};
 const dir=opt+(b.readUInt16LE(opt)===0x20b?112:96),imports=[];let at=offset(b.readUInt32LE(dir+8));
 while(b.readUInt32LE(at+12)){const start=offset(b.readUInt32LE(at+12));imports.push(b.toString('ascii',start,b.indexOf(0,start)));at+=20;}
 console.log(JSON.stringify({path,subsystem:b.readUInt16LE(opt+68),imports}));
}
