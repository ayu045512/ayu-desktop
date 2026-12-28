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

test('every released component family and recent operation is documented in both languages',()=>{
  for(const language of ['zh-CN','zh-TW','en']){
    const markup=usageGuideMarkup(language);
    assert.equal((markup.match(/<details /g)||[]).length,8);
    assert.doesNotMatch(markup,/data-action=|<script|<iframe/);
  }
  const zh=usageGuideMarkup('zh-CN'),en=usageGuideMarkup('en');
  for(const topic of ['环形应用选择器','灵动收纳盒','游戏展示卡','系统快捷组件','联网查找','Alt ×2','剪切板历史','调整层级','回退上一版本'])assert.ok(zh.includes(topic),topic);
  for(const topic of ['Ring app selector','Dynamic storage box','Game cover card','System shortcuts','Online cover search','Alt ×2','Clipboard history','Relative widget layering','rollback'])assert.ok(en.includes(topic),topic);
});
