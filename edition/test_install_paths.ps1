param([Parameter(Mandatory=$true)][string]$Installer,[string]$LegacySourceZip)
# Tests the exact packaged installer in an isolated temporary tree. No registry,
# shortcuts, installed application, real customer files, or UI input are changed.
$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[Text.Encoding]::UTF8
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
$assembly=[Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $Installer).Path)
$edition=$assembly.GetType('Edition',$true)
$flags=[Reflection.BindingFlags]'Static,NonPublic'
function Call([string]$name,[object[]]$argsList) {
    $method=$edition.GetMethod($name,$flags)
    if($null -eq $method){throw "Method absent: $name"}
    $unwrapped=[Collections.Generic.List[object]]::new()
    foreach($arg in $argsList){$unwrapped.Add($arg.PSObject.BaseObject)}
    $method.Invoke($null,$unwrapped.ToArray())
}
function Resolve([string]$path,[bool]$picked) { Call 'ResolveInstallTarget' @($path,$picked) }
function Equal($actual,$expected,[string]$label) {
    if($actual -ne $expected){throw "$label : expected '$expected', got '$actual'"}
    "PASS $label"
}
function Reject([string]$path,[bool]$picked,[string]$label) {
    $refused=$false
    try{[void](Resolve $path $picked)}catch{$refused=$true}
    if(!$refused){throw "Unexpectedly accepted: $label"}
    "PASS $label"
}
# TEMP may use an 8.3 alias on hosted Windows runners. Resolve the real
# spelling of the existing fixture independently of the installer before
# constructing expected destinations; keep the exact equality assertions.
Add-Type -TypeDefinition @"
using System;
using System.Text;
using System.ComponentModel;
using System.Runtime.InteropServices;
public static class AyuInstallPathFixture {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern uint GetLongPathName(string path, StringBuilder output, uint capacity);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern uint GetShortPathName(string path, StringBuilder output, uint capacity);
    public static string LongPath(string path) {
        var buffer = new StringBuilder(32768);
        uint count = GetLongPathName(path, buffer, (uint)buffer.Capacity);
        if (count == 0) throw new Win32Exception(Marshal.GetLastWin32Error());
        if (count >= buffer.Capacity) throw new InvalidOperationException("Fixture path is too long");
        return buffer.ToString();
    }
    public static string ShortPath(string path) {
        var buffer = new StringBuilder(32768);
        uint count = GetShortPathName(path, buffer, (uint)buffer.Capacity);
        return count == 0 || count >= buffer.Capacity ? path : buffer.ToString();
    }
}
"@
$rootInput=Join-Path $env:TEMP ('AyuPath-'+[Guid]::NewGuid().ToString('N').Substring(0,8))
New-Item -ItemType Directory -Path $rootInput | Out-Null
$root=[AyuInstallPathFixture]::LongPath($rootInput)
$parent=Join-Path $root 'Software'
New-Item -ItemType Directory -Path $parent | Out-Null
$marker=Join-Path $parent 'other-app.txt'
Set-Content -LiteralPath $marker -Value 'unrelated customer fixture'
$hash=(Get-FileHash -LiteralPath $marker).Hash
$child=Join-Path $parent '阿虞桌面'
Equal (Resolve $parent $true) $child 'browse occupied parent'
Equal (Resolve $parent $false) $child 'type occupied parent'
$aliasParent=Join-Path $rootInput 'Software'
Equal (Resolve $aliasParent $true) $child 'browse parent through original TEMP spelling'
Equal (Resolve $aliasParent $false) $child 'type parent through original TEMP spelling'
$shortParent=[AyuInstallPathFixture]::ShortPath($parent)
if($shortParent -ne $parent) {
    Equal (Resolve $shortParent $true) $child 'browse occupied parent through actual 8.3 alias'
    Equal (Resolve $shortParent $false) $child 'type occupied parent through actual 8.3 alias'
} else {
    Write-Host 'NOTE: filesystem has no distinct 8.3 alias for this fixture'
}
Equal (Test-Path -LiteralPath $child) $false 'resolution has no filesystem side effects'
Equal (Call 'ValidateTarget' @($child)) $false 'resolved target is first install'
$empty=Join-Path $root 'Empty'
New-Item -ItemType Directory -Path $empty | Out-Null
Equal (Resolve $empty $true) (Join-Path $empty '阿虞桌面') 'browse empty parent'
Equal (Resolve $empty $false) $empty 'explicit typed empty directory remains exact'
$dedicated=Join-Path $empty '阿虞桌面'
New-Item -ItemType Directory -Path $dedicated | Out-Null
Equal (Resolve $dedicated $true) $dedicated 'no duplicate folder when dedicated name selected'
$english=Join-Path $root 'Ayu Desktop'
New-Item -ItemType Directory -Path $english | Out-Null
Equal (Resolve $english $true) $english 'English dedicated folder unchanged'
$custom=Join-Path $root 'Custom'
Equal (Resolve $custom $false) $custom 'typed custom new directory stays exact'
$dataOnly=Join-Path $root 'DataOnly'
New-Item -ItemType Directory -Path (Join-Path $dataOnly 'Data') -Force | Out-Null
Equal (Resolve $dataOnly $true) (Join-Path $dataOnly '阿虞桌面') 'ordinary Data-only parent not mistaken for upgrade'
$collision=Join-Path $root 'Collision'
$collisionChild=Join-Path $collision '阿虞桌面'
New-Item -ItemType Directory -Path $collisionChild -Force | Out-Null
Set-Content -LiteralPath (Join-Path $collisionChild 'other.txt') -Value 'must not overwrite'
Reject $collision $true 'occupied unrelated dedicated child refused'
Reject $collisionChild $false 'dedicated directory containing unrelated files refused'
Reject $marker $true 'existing file is not an install directory'
Reject '\\server\share' $true 'UNC path rejected'
$junction=Join-Path $root 'Linked'
New-Item -ItemType Junction -Path $junction -Target $empty | Out-Null
Reject $junction $true 'junction parent rejected'
Reject (Join-Path $junction 'child') $false 'junction ancestor rejected'
# Exercise the real form's text-change path without showing it or installing.
$formType=$edition.GetNestedType('SetupForm',[Reflection.BindingFlags]'NonPublic')
$form=[Activator]::CreateInstance($formType,$true)
$instanceFlags=[Reflection.BindingFlags]'Instance,NonPublic'
try {
    $destination=$formType.GetField('destination',$instanceFlags).GetValue($form)
    $status=$formType.GetField('status',$instanceFlags).GetValue($form)
    $start=$formType.GetField('start',$instanceFlags).GetValue($form)
    $destination.Text=$parent
    Equal $status.Text ('实际安装位置：'+$child) 'real form previews resolved first-install path'
    Equal $start.Text '开始安装' 'real form displays first-install action'
} finally {$form.Dispose()}
$driveRoot=[IO.Path]::GetPathRoot($root)
$driveChild=Join-Path $driveRoot '阿虞桌面'
if(!(Test-Path -LiteralPath $driveChild)){
    Equal (Resolve $driveRoot $true) $driveChild 'browse drive root uses dedicated child'
    Equal (Test-Path -LiteralPath $driveChild) $false 'drive root resolution did not create anything'
}
# Actual unpack into the resolved child; only fixture files.
[void](Call 'Extract' @($child,[Action[int]]{param($i)}))
Equal (Test-Path -LiteralPath (Join-Path $child 'AyuShell.exe')) $true 'fresh executable extracted in child'
Equal ([version](Get-Item -LiteralPath (Join-Path $child 'AyuShell.exe')).VersionInfo.FileVersion).ToString(3) '1.0.1' 'full fresh executable version'
Equal (Test-Path -LiteralPath (Join-Path $child 'Data')) $false 'no preloaded personal configuration'
Equal ((Get-FileHash -LiteralPath $marker).Hash) $hash 'unrelated parent file unchanged'
Equal (Resolve $child $true) $child 'recognized installed directory unchanged when browsed'
Equal (Resolve $parent $true) $child 'recognized installed child selected from parent'
Equal (Call 'LooksLikeUpgrade' @($child)) $true 'recognized installation has upgrade mode'
# Simulate a genuinely installed custom directory by using the exact package
# executable as its identity, not just a generic directory called Data.
New-Item -ItemType Directory -Path $custom | Out-Null
Copy-Item -LiteralPath (Join-Path $child 'AyuShell.exe') -Destination (Join-Path $custom 'AyuShell.exe')
Equal (Resolve $custom $true) $custom 'recognized custom upgrade directory unchanged'
# Verify the existing update transaction still preserves its private data.
$data=Join-Path $child 'Data'
New-Item -ItemType Directory -Path $data | Out-Null
$config=Join-Path $data 'fixture.json'
Set-Content -LiteralPath $config -Value '{"fixture":"keep"}'
$configHash=(Get-FileHash -LiteralPath $config).Hash
# Confirm exact known previously distributed assets retire, but a user-modified
# file of the same name never gets deleted. Real legacy bytes are optional
# local test input, never shipped with the public source.
$oldAssets=@{
    'assets/fonts/GeosansLight.ttf'='ea0832b1a549c82ab2a0945ff456c41d134478a8337e1cf0201806bf84a96f40'
    'assets/fonts/Ruthligos.ttf'='3f080183223f55cc36eaee935541efa906386724f8df69e1a2ceb3fc24f7ad99'
    'assets/fonts/Anurati.otf'='9b6c41cb089ea9f682f177d2a5dc21e1828c39e6f20b9a4c11d999de912e00c3'
    'assets/fonts/Futurist Fixed-width.ttf'='fa56b33c155da968b982129f945a985637bbde3c6a132930d1f2ca21857f902a'
    'assets/notifications/off-work-squidward.wav'='f388de714b023581ce957b60ab5bf13e160e8f6dfbcdd834ba31230e4d884ab1'
    'assets/notifications/off-work-squidward.png'='17d67fa370c9d46eb83371b586ff97c33b6cc2111bc73ad5099859e0b6702a88'
}
$retired=@{}
foreach($entry in (Call 'RetiredFiles' @())){$retired[$entry.Key]=$entry.Value}
foreach($asset in $oldAssets.Keys){
    foreach($where in @('ui','ui-recovery')){
        $entryName="$where/$asset"
        Equal $retired[$entryName] $oldAssets[$asset] "known retired hash $entryName"
        Equal (Test-Path -LiteralPath (Join-Path $child $entryName)) $false "not installed $entryName"
    }
    $modified=Join-Path $child "ui-recovery/$asset"
    New-Item -ItemType Directory -Path (Split-Path $modified -Parent) -Force|Out-Null
    Set-Content -LiteralPath $modified -Value 'synthetic user-modified file, not original asset'
}
$oldZip=$null
if($LegacySourceZip){
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $oldZip=[IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $LegacySourceZip).Path)
    try{
        foreach($asset in $oldAssets.Keys){
            $entry=$oldZip.GetEntry("Ayu/native-rebuild/ui/$asset")
            if(!$entry){throw "Missing known legacy test input: $asset"}
            $old=Join-Path $child "ui/$asset"
            New-Item -ItemType Directory -Path (Split-Path $old -Parent) -Force|Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$old,$false)
            Equal (Get-FileHash -LiteralPath $old).Hash.ToLowerInvariant() $oldAssets[$asset] "verified legacy fixture $asset"
        }
    }finally{$oldZip.Dispose()}
}
$backup=Call 'UpdateFiles' @($child,[Action[int]]{param($i)},[Action]{})
foreach($asset in $oldAssets.Keys){
    $modified=Join-Path $child "ui-recovery/$asset"
    Equal (Get-Content -LiteralPath $modified -Raw).Trim() 'synthetic user-modified file, not original asset' "user-modified file retained $asset"
    if($LegacySourceZip){
        Equal (Test-Path -LiteralPath (Join-Path $child "ui/$asset")) $false "stock legacy asset retired $asset"
        Equal (Get-FileHash -LiteralPath (Join-Path $backup "ui/$asset")).Hash.ToLowerInvariant() $oldAssets[$asset] "stock legacy asset safely backed up $asset"
    }
}
Equal ((Get-FileHash -LiteralPath $config).Hash) $configHash 'upgrade retains existing user data'
Equal ((Get-FileHash -LiteralPath (Join-Path $backup 'Data\fixture.json')).Hash) $configHash 'upgrade retains data in backup'
Equal ((Get-FileHash -LiteralPath $marker).Hash) $hash 'upgrade leaves parent untouched'
"PASS isolated installer destination and upgrade matrix; fixtures at $root"

