import test from 'node:test';
import assert from 'node:assert/strict';
import {usageGuideMarkup} from '../usage-guide.js';

test('offline usage text accurately describes taskbar options and archive behaviour',()=>{
  const zh=usageGuideMarkup('zh-CN');
  assert.match(zh,/智能切换模式、Windows 原生模式或大 Dock 模式/);
  assert.doesNotMatch(zh,/紧凑 Dock/);
  assert.match(zh,/确认文件名后自动归类并移动/);
  assert.match(zh,/关闭时，新项目留在桌面/);
  assert.match(zh,/不要公开上传完整报告/);
  assert.match(zh,/即使是最小摘要也要人工检查、脱敏/);
  assert.match(zh,/移除图标不等于删除源文件/);

  const en=usageGuideMarkup('en');
  assert.match(en,/Smart switching, Windows native mode and Large Dock mode/);
  assert.doesNotMatch(en,/Compact Dock/);
  assert.match(en,/classified and moved after naming/);
  assert.match(en,/new items stay on the desktop/);
  assert.match(en,/Review and redact even minimal summaries/);
  assert.match(en,/Do not upload full reports publicly/);
  assert.match(en,/Removing an icon is not the same as deleting its source/);
});
