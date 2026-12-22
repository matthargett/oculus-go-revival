// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {sampleRoot} from './controls.mjs';
import {observeFork} from './fork.mjs';

const root='http://127.0.0.1:37919/12345678-1234-1234-1234-123456789abc/';
const page='tests/sponza.html';
const url=root+page+'?packed=1';

test('allow the exact query only in fork mode',()=>{
  const tab={type:'page',url},allowed=new Set([page]);
  assert.equal(sampleRoot(tab,allowed),null);
  assert.equal(sampleRoot(tab,allowed,true)?.href,root);
  assert.equal(sampleRoot({...tab,url:url+'&other=1'},allowed,true),null);
  assert.equal(sampleRoot({...tab,url:url.replace('127.0.0.1','localhost')},allowed,true),null);
});

test('never replace a changed fork response or accept a missing file',async()=>{
  const calls=[];
  const reader=observeFork(root,[page],async method=>{
    calls.push(method);return {body:'<html>unexpected</html>'};
  });
  const requestId='2';
  reader.event('Network.responseReceived',{requestId,type:'Document',response:{url,status:200}});
  reader.event('Network.loadingFinished',{requestId});
  const observe=observer=>observer.proof(async()=>{},()=>{});
  await assert.rejects(observe(reader),/Unexpected fork response/);
  assert.deepEqual(calls,['Network.getResponseBody']);
  await assert.rejects(observe(observeFork(root,[page],null)),/Missing fork responses/);
});

test('report the response status and resource type when the fixture fails',async()=>{
  const reader=observeFork(root,[page],null);
  reader.event('Network.responseReceived',{requestId:'1',type:'Document',response:{url,status:404}});
  await assert.rejects(reader.proof(async()=>{},()=>{}),/tests\/sponza.html 404 Document/);
});
