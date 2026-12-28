import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';

const version = '1.0.2';
const numericVersion = '1,0,2,0';
const legacyVersion = '1.1.7';
const read = relative => fs.readFileSync(new URL(`../../${relative}`, import.meta.url), 'utf8');

test('build and update policy identify the 1.0.2 Ayu release', () => {
  assert.equal(read('CMakeLists.txt').match(/project\(LumeNativeRebuild VERSION ([\d.]+)/)?.[1], version);
  assert.equal(read('core/application_settings/application_settings.h').match(/CurrentVersion\[\] = "([\d.]+)"/)?.[1], version);
  assert.equal(read('core/application_settings/application_settings.h').match(/CurrentRelease\[\] = "([\d.]+)"/)?.[1], '1.0.2.1');
});

test('Windows numeric and display resource versions match the new release', () => {
  const resource = read('platform/windows/lume_app.rc');
  assert.equal(resource.match(/FILEVERSION\s+([\d,]+)/)?.[1], numericVersion);
  assert.equal(resource.match(/PRODUCTVERSION\s+([\d,]+)/)?.[1], numericVersion);
  for (const field of ['FileVersion', 'ProductVersion']) {
    assert.equal(resource.match(new RegExp(`VALUE "${field}", "([\\d.]+)"`))?.[1], version);
  }
});

test('Ayu installer and source package use the public release version', () => {
  const installer = read('../edition/Setup.cs');
  const packager = read('../edition/package.py');
  assert.ok(installer.includes('AssemblyVersion("'+version+'")'));
  assert.ok(installer.includes('AssemblyFileVersion("'+version+'")'));
  assert.ok(installer.includes('{"DisplayVersion","'+version+'"}'));
  assert.ok(installer.includes('previousDevelopmentBuild'));
  assert.ok(packager.includes("version='"+version+"'"));
  assert.ok(packager.includes("product=f'Ayu-Desktop-{version}'"));
  // The old upstream installer is retained as source and is never the
  // actual Ayu distribution path.
  const upstream=read('packaging/LumeSetup.iss');
  assert.equal(upstream.match(/^AppVersion=([\d.]+)/m)?.[1],legacyVersion);
});
test('manager and native preview display 1.0.2 and the new brand', () => {
  assert.ok(read('ui/application-settings.js').includes('> '+version+'</div>'));
  assert.ok(read('platform/windows/native_home_window.cpp').includes('阿虞 '+version));
  assert.match(read('ui/index.html'), /<title>阿虞桌面<\/title>/);
  assert.ok(read('platform/windows/webview_page_window.cpp').includes('https://ayu.localhost/index.html'));
  assert.ok(read('platform/windows/lume_app.rc').includes('VALUE "CompanyName", "ayu"'));
  // Upstream compatibility protocol/user-agent strings and attribution are
  // not user-facing product version strings.
});

test('protected playback audit stays inside the new workspace', () => {
  const audit = read('tests/unit/wallpaper_protected_playback_test.cpp');
  assert.ok(audit.includes('lume1.0.3\\\\native-rebuild\\\\build-artifacts\\\\wallpaper-library-audit'));
  assert.doesNotMatch(audit, /lume1\.0\.2\.1/);
});
