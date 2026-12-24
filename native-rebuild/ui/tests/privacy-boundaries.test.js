import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {createBridge,validHostMessage} from '../bridge.js';

const read = relative=>readFileSync(new URL(relative,import.meta.url),'utf8');

test('minimal and detailed diagnostic export are distinct explicit commands',()=>{
  const sent=[];
  const bridge=createBridge({postMessage:message=>sent.push(message)});
  assert.equal(bridge.diagnosticReport('create'),true);
  assert.equal(bridge.diagnosticReport('create-detailed'),true);
  assert.deepEqual(sent.map(message=>message.action),['create','create-detailed']);
  assert.equal(bridge.diagnosticReport('send-report-to-server'),false);
  assert.equal(validHostMessage({version:1,type:'diagnostic-report-state',status:'cancelled',action:'create'}),true);
  const ui=read('../application-settings.js');
  assert.match(ui,/data-support-action="create-detailed"/);
  assert.match(ui,/data-support-action="open-help"/);
  assert.doesNotMatch(ui,/https:\/\/www\.lumedesktop\.com\/bugs/);
  assert.match(ui,/button\.dataset\.supportAction==='open-help'\)\{render\('guide'\);return;\}/);
  const host=read('../../apps/shell/desktop_application.cpp');
  assert.match(host,/report->action=="create-detailed"[\s\S]+MB_DEFBUTTON2\)==IDYES;[\s\S]+if\(confirmed\) StartDiagnosticJob\(DiagnosticJob::Report,report->note,true\)/);
  assert.doesNotMatch(host,/https:\/\/www\.lumedesktop\.com\/bugs/);
});

test('production manager resources use local origin, legacy fixtures are verification-only',()=>{
  const native=read('../../platform/windows/webview_page_window.cpp');
  assert.match(native,/constexpr std::wstring_view origin=L"https:\/\/ayu\.localhost\/";/);
  assert.match(native,/state_->legacyPage=verification&&/);
  assert.match(native,/COREWEBVIEW2_PERMISSION_STATE_DENY/);
  assert.match(native,/put_AreHostObjectsAllowed\(FALSE\)/);
  // User-click feedback copy uses native clipboard, independent of web permission.
  const host=read('../../apps/shell/desktop_application.cpp');
  assert.match(host,/case DiagnosticJob::Copy:[\s\S]+CopyText\(result->text\)/);
});
