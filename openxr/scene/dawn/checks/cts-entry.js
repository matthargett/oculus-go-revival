import {builderIterateCasesWithSubcases} from './webgpu/src/common/framework/params_builder.ts';
import {g as clear} from './webgpu/src/webgpu/api/operation/command_buffer/clearBuffer.spec.ts';
import {g as copy} from './webgpu/src/webgpu/api/operation/command_buffer/copyBufferToBuffer.spec.ts';
import {g as write} from './webgpu/src/webgpu/api/operation/queue/writeBuffer.spec.ts';

import {g as verifyClear} from './webgpu/src/webgpu/api/validation/encoding/cmds/clearBuffer.spec.ts';
import {g as verifyCopy} from './webgpu/src/webgpu/api/validation/encoding/cmds/copyBufferToBuffer.spec.ts';

let total=0,bad=0,nCases=0,nFailedCases=0;
for (const [prefix,suite] of Object.entries({clear,copy,write,verifyClear,verifyCopy})) {
  for (const test of suite.iterate()) {
    if(test.testPath.join(',')==='buffer,device_mismatch'){
      go('report',prefix+' skipped device mismatch (single-device harness)');
      continue;
    }
    if (!test.testFn || test.beforeFn || test.isUnimplemented)
      throw Error('Unsupported test setup');
    const name=prefix+'.'+test.testPath.join('.');
    let checks=0,failures=0;
    const batches=test.testCases?builderIterateCasesWithSubcases(test.testCases,null):[[{},undefined]];
    for(const [args,subcases] of batches) {
      nCases++;
      const before=failures;
      for(const extras of subcases ?? [{}]) {
        const params={...args,...extras};
        const t=new test.fixture(params);
        try {
          go('reset');
          if(test.testFn(t)!==undefined || !(prefix.startsWith('verify') ? t.validations : t.readbacks)) throw Error('unverified test');
          go('check');
        } catch(e) {
          if(failures<3) go('report','FAIL '+name+': '+JSON.stringify(params)+' '+e+' '+e.stack);
          failures++;
        }
        checks++;
      }
      if(failures!==before) nFailedCases++;
    }
    go('report',name+' subcases='+checks+' failures='+failures);
    total+=checks;bad+=failures;
  }
}
go('report','GPUWeb CTS cases='+nCases+' failedCases='+nFailedCases+' executed='+total+' failedSubcases='+bad);
if(bad || !total) throw Error('CTS incomplete or failed');
