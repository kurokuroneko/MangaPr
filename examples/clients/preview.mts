// SPDX-License-Identifier: AGPL-3.0-only
// Node with TypeScript stripping. No server, browser permissions or npm packages.
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { resolve } from 'node:path';
import { readFile, writeFile } from 'node:fs/promises';
import { createHash } from 'node:crypto';

const child = spawn(resolve(process.argv[2]), ['stdio'], {
    windowsHide: true, stdio: ['pipe','pipe','inherit']
});
const lines = createInterface({input:child.stdout, crlfDelay:Infinity})[Symbol.asyncIterator]();
const timeout = setTimeout(() => child.kill(), 60000);
async function call(job:Record<string,unknown>) {
    child.stdin.write(JSON.stringify(job)+'\n');
    const line = await lines.next();
    if (line.done) throw Error('Unexpected CLI exit');
    const reply = JSON.parse(line.value);
    if (reply.version !== 1 || !reply.ok) throw Error(JSON.stringify(reply.error ?? reply.version));
    return reply.result;
}
type Cell = {source:number|null,rotation:number,box_mm:[number,number,number,number]};
async function preview() {
    const api = await call({command:'schema'});
    if (!api.features?.includes('color_detection')) throw Error('Requires v0.2.0+');
    const input='examples/color-check.pdf';
    const book=await call({command:'inspect',input,geometry:true,color:true});
    const plan=await call({command:'plan',pages:book.pages,detail:'all',rows:1,cols:2,
        paper:[297,210],flip:'short',binding:'left',imposition:'signature'});
    const [width,height]=plan.paper_mm;
    const cache = new Map<number,string>();
    let html='<!doctype html><meta charset="utf-8"><title>MangaPr</title>'+
        '<style>body{font:16px system-ui;background:#edece6;color:#234;margin:4%}'+
        'svg{width:48%;background:white;margin-right:1%}details{margin:1em 0}summary{cursor:pointer}</style>'+
        '<h1>MangaPr · 正面 / 背面</h1><p>疑似彩页 '+book.color.candidates.join(', ')+'</p>';
    for(const batch of plan.batches) for(const item of batch.items){
        html+='<details open><summary>第 '+item.sheet+' 张</summary>';
        for(const face of ['front','back']){
            html+='<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 '+width+' '+height+'">';
            for(const cell of item[face] as Cell[]){
                const page=cell.source;
                if(page===null) continue;
                if(!cache.has(page)){
                    const image=await call({command:'thumbnail',input,page,max_edge:640});
                    cache.set(page,image.base64);
                }
                const [x,y,u,v]=cell.box_mm;
                html+='<image x="'+x+'" y="'+y+'" width="'+(u-x)+'" height="'+(v-y)+
                    '" preserveAspectRatio="xMidYMid meet" transform="rotate('+cell.rotation+
                    ' '+(x+u)/2+' '+(y+v)/2+')" href="data:image/png;base64,'+cache.get(page)+'"/>';
            }
            html+='<path stroke="orange" stroke-dasharray="2 2" d="M'+plan.fold_mm+' 0v'+height+'"/></svg>';
        }
        html+='</details>';
    }
    await writeFile('preview.html',html,{flag:'wx'});
    console.log('Open preview.html locally');
}
try {
    if(process.argv[3]==='--layout'){
        // Use only a trusted plan.json from your own extracted project.
        const job=JSON.parse(await readFile('plan.json','utf8'));
        if(job.command!=='plan') throw Error('Expected a plan');
        const plan=await call(job);
        delete plan.subset;
        const hash=createHash('sha256').update(JSON.stringify(plan),'utf8').digest('hex');
        const manifest=JSON.parse(await readFile('project.json','utf8'));
        if(hash!==manifest.project.layout) throw Error('Layout mismatch');
        console.log('Layout matches',hash);
    }else await preview();
}finally{
    clearTimeout(timeout);
    child.stdin.end();
}
