// Host only the buffer methods needed by the selected upstream operation tests.
// Every write, command, validation scope and readback is performed by Dawn.
import { GPUConst } from './webgpu/src/webgpu/constants.ts';
globalThis.GPUBufferUsage=GPUConst.BufferUsage;
export const kResourceStates=['valid','invalid','destroyed'];
function bytes(view){return new Uint8Array(view.buffer,view.byteOffset,view.byteLength);}
function allocate(size,usage,contents){
  return {size,id:go('allocate',size,usage,contents),destroy(){go('destroy',this.id);}};
}
class Encoder {
  constructor(){go('begin');}
  clearBuffer(buffer,offset=0,size=buffer.size-offset){go('clear',buffer.id,offset,size);}
  copyBufferToBuffer(src,...rest){
    const [srcOffset,dst,dstOffset,size]=typeof rest[0] === 'number'
      ? rest : [0,rest[0],0,rest[1]];
    go('copy',src.id,srcOffset,dst.id,dstOffset,size ?? src.size-srcOffset);
  }
  finish(){go('finish');return this;}
}
const queue={
  submit(commands){
    if(commands.length!==1 || !(commands[0] instanceof Encoder)) throw Error('expected one command');
    go('submit');
  },
  writeBuffer(buf,offset,data,first=0,count){
    const unit=data.BYTES_PER_ELEMENT ?? 1;
    const input=data instanceof ArrayBuffer ? new Uint8Array(data) : bytes(data);
    const start=unit*first;
    const size=count===undefined ? input.byteLength - start : unit*count;
    if (size<0 || size%4 || start+size>input.byteLength) throw Error('writeBuffer source range');
    go('write',buf.id,offset,input.slice(start,start+size).buffer);
  }
};
export class AllFeaturesMaxLimitsGPUTest {
  constructor(params) {
    this.params=params;
    this.device={createCommandEncoder:()=>new Encoder(),queue,
      pushErrorScope(type){if(type!=='validation') throw Error('unsupported scope');go('push');},
      popErrorScope(){go('pop');}
    };
    this.queue=queue;
    this.readbacks=0;
    this.validations=0;
  }
  debug(){} // Optional diagnostic string in writeBuffer.
  makeBufferWithContents(data,usage){return allocate(data.byteLength,usage,bytes(data).slice().buffer);}
  createBufferTracked({size,usage}){return allocate(size,usage);}
  expectValidationError(fn,expected=true) {
    this.validations++;
    if (!expected) return fn();
    go('push');
    try { fn(); } finally { go('pop'); }
  }
  expectGPUBufferValuesEqual(buf,values) {
    go('compare',buf.id,bytes(values).slice().buffer);
    this.readbacks++;
  }
}
