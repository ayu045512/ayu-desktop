param([Parameter(Mandatory=$true)][string]$Installer,[string]$PreviousInstaller)
# Exact installer transaction on isolated fixtures. No registry, running desktop or user data modified.
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
$assembly=[Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $Installer).Path)
$edition=$assembly.GetType('Edition',$true)
$flags=[Reflection.BindingFlags]'Static,NonPublic'
function Call([string]$name,[object[]]$argsList){
  $m=$edition.GetMethod($name,$flags)
  if(!$m){throw "Absent method $name"}
  $unwrapped=[Collections.Generic.List[object]]::new()
  foreach($a in $argsList){$unwrapped.Add($a.PSObject.BaseObject)}
  $m.Invoke($null,$unwrapped.ToArray())
}
function Equal($a,$b,[string]$label){if($a -ne $b){throw "$label : mismatch"};"PASS $label"}
function Inventory([string]$folder){
  $map=[ordered]@{}
  foreach($file in (Get-ChildItem -LiteralPath $folder -File -Recurse | Sort-Object FullName)){
    $name=$file.FullName.Substring($folder.Length+1).Replace('\','/')
    if($name -match '^(Data|AyuBackup-[^/]+|Stage-[^/]+)/'){continue}
    $map[$name]=(Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
  }
  return ($map|ConvertTo-Json -Compress)
}
$root=Join-Path ([IO.Path]::GetTempPath()) ('AyuRollbackTest-'+[Guid]::NewGuid().ToString('N').Substring(0,10))
$root=[IO.Path]::GetFullPath($root)
$target=Join-Path $root 'Ayu'
New-Item -ItemType Directory -Path $root|Out-Null
if($PreviousInstaller){
  $old=(Resolve-Path -LiteralPath $PreviousInstaller).Path
  $p=Start-Process -FilePath $old -ArgumentList @('--extract-only',('"'+$target+'"')) -WindowStyle Hidden -Wait -PassThru
  Equal $p.ExitCode 0 'exact previous installer extraction'
}else{
  [void](Call 'Extract' @($target,[Action[int]]{param($i)}))
  Set-Content -LiteralPath (Join-Path $target 'ui/app.js') -Value 'synthetic previous program bytes'
  Remove-Item -LiteralPath (Join-Path $target 'ui/daily-update-reminder.js')
}
$before=Inventory $target
New-Item -ItemType Directory -Path (Join-Path $target 'Data')|Out-Null
$data=Join-Path $target 'Data\fixture.json'
Set-Content -LiteralPath $data -Value '{"keep":true}'
$dataHash=(Get-FileHash -LiteralPath $data).Hash
$backup=Call 'UpdateFiles' @($target,[Action[int]]{param($i)},[Action]{})
$journal=Join-Path $backup '.ayu-rollback-v2'
Equal (Test-Path -LiteralPath $journal) $true 'successful update records rollback journal'
$current=Call 'Files' @('Files')
$after=Inventory $target
Equal (Get-FileHash -LiteralPath $data).Hash $dataHash 'update leaves personal data untouched'
$oldFile=Join-Path $backup 'ui/app.js'
$oldBytes=[IO.File]::ReadAllBytes($oldFile)
[IO.File]::WriteAllText($oldFile,'corrupt backup')
$rejected=$false
try{[void](Call 'RestoreBackup' @($target,$backup,$current))}catch{$rejected=$true}
Equal $rejected $true 'tampered backup rejected'
Equal (Inventory $target) $after 'tampered backup leaves current program unchanged'
[IO.File]::WriteAllBytes($oldFile,$oldBytes)
# Lock the final installed file. Integrity preflight can read but move fails.
$guard=[IO.File]::Open((Join-Path $target 'Uninstall.exe'),[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
try{
  $rejected=$false
  try{[void](Call 'RestoreBackup' @($target,$backup,$current))}catch{$rejected=$true}
  Equal $rejected $true 'locked current binary aborts rollback'
}finally{$guard.Dispose()}
Equal (Inventory $target) $after 'failed rollback reverses already moved program files'
Equal (Test-Path -LiteralPath $journal) $true 'rollback remains available after reversible failure'
[void](Call 'RestoreBackup' @($target,$backup,$current))
Equal (Inventory $target) $before 'previous program file set and SHA256 restored exactly'
Equal (Get-FileHash -LiteralPath $data).Hash $dataHash 'rollback keeps latest personal data'
Equal (Test-Path -LiteralPath $journal) $false 'completed rollback cannot be replayed'
"PASS rollback corruption rejection, transaction reversal and byte-for-byte restoration"
$resolved=(Resolve-Path -LiteralPath $root).Path
$temp=[IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')+'\'
if(!$resolved.StartsWith($temp,[StringComparison]::OrdinalIgnoreCase) -or (Split-Path $resolved -Leaf) -notmatch '^AyuRollbackTest-[a-f0-9]{10}$'){throw 'Fixture cleanup refused'}
Remove-Item -LiteralPath $resolved -Recurse -Force
