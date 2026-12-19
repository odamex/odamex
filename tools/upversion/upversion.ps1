### Upversion.ps1
### Uses regexes to intelligently update code files to the new version and year.
### Designed to be run in the base git path

$majminpatchRegex = "(\d+)[.](\d+)[.](\d+)"
$majminpatchCommaRegex = "(\d+)[, ]+(\d+)[, ]+(\d+)"
$majminpatchbuildCommaRegex = "(\d+)[,](\d+)[,](\d+)[,](\d+)"
$configverRegex = '((?:#define\s+CONFIGVERSIONSTR\s+"|#define\s+SAVESIG\s+"ODAMEXSAVE))\d{6}(")'
$yearRegex = "2006-(\d{4})"
$metainfoReleaseRegex = '(?m)^(\s*<release version=")\d+\.\d+\.\d+(" date="YYYY-MM-DD"\s*/>)'

$maj = "$env:MAJORVERSION"
$min = "$env:MINORVERSION"
$patch = "$env:PATCHVERSION"

if ([String]::IsNullOrWhiteSpace($maj)) {
    $maj = "12"
}

if ([String]::IsNullOrWhiteSpace($min)) {
    $min = "0"
}

if ([String]::IsNullOrWhiteSpace($patch)) {
    $patch = "0"
}

$curYear = (Get-Date).year

$majminpatch = "$maj.$min.$patch"
$majminpatchcomma = "$maj, $min, $patch"
$majminpatchbuildComma = "$maj,$min,$patch,0"

if (([int]$maj -le 9) -and ([int]$min -le 9) -and ([int]$patch -le 9))
{
  $configver = "$maj" + "$min" + "$patch"
}
else
{
  $configver = $maj.PadLeft(3, '0') + $min.PadLeft(2, '0') + $patch.PadLeft(1, '0')
}

$year = "2006-$curYear"

$majminpatchFiles = @(
'.\README',
'.\CMakeLists.txt',
'.\ag-odalaunch\res\Info.plist',
'.\common\version.h',
'.\odalaunch\res\Info.plist',
'.\switch.cmake',
'.\tools\upversion\upversion.ini'
)

$majminpatchCfgs = Get-ChildItem '.\config-samples' -Filter "*.cfg"

$yearFiles = Get-ChildItem . -Recurse -File | Where-Object { $_.DirectoryName -notmatch '\\(build|out|libraries)(\\|$)' }

$majminpatchCommaFiles = @(
'.\odalpapi\net_packet.h',
'.\common\version.h'
)

$majminpatchCommaSpaceFiles = @(
'.\CMakeLists.txt'
)

$configverFiles = @(
'.\common\version.h'
)

$metainfoReleaseFiles = @(
'.\packaging\linux\net.odamex.Odamex.releases.xml'
)

# Committed cvar documentation embeds the version -- cvardocs-check fails if it's stale.
$cvardocVersionRegex = '("odamex_version"\s*:\s*")\d+\.\d+\.\d+(")'
# The configver cvar defaults to CONFIGVERSIONSTR -- match its "default" within the same cvar object.
$cvardocConfigverRegex = '("default"\s*:\s*")\d{6}("[^{}]*?"name"\s*:\s*"configver")'
$cvardocFiles = @(
'.\odalaunch\res\odamex_cvardoc.json',
'.\odalaunch\res\odasrv_cvardoc.json'
)

# Update simple versions in individual files (e.g. 10.4.0)
foreach ($file in $majminpatchFiles) {
   $content = Get-Content -Raw $file

   if ($content -match $majminpatchRegex) {
        Write-Output "MajMinPatch Match found in $file"

        $newcontent = $content -replace $majminpatchRegex, $majminpatch
        Set-Content -Path $file -Value $newcontent -NoNewline
        Write-Output "Replaced MajMinPatch in $file"

   }
}



# Update simple versions in configs (e.g. 10.4.0)
foreach ($file in $majminpatchCfgs) {
   $filename = $file.FullName

   $content = Get-Content -Raw $filename

   if ($content -match $majminpatchRegex) {
        Write-Output "MajMinPatch Match found in $filename"

        $newcontent = $content -replace $majminpatchRegex, $majminpatch
        Set-Content -Path $filename -Value $newcontent -NoNewline
        Write-Output "Replaced MajMinPatch in $filename"
   }
}

# Update simple versions with commas (e.g. 10, 4, 0)
foreach ($file in $majminpatchCommaFiles) {
   $content = Get-Content -Raw $file

   if ($content -match $majminpatchCommaRegex) {
        Write-Output "MajMinPatchComma Match found in $file"

        $newcontent = $content -replace $majminpatchCommaRegex, $majminpatchcomma
        Set-Content -Path $file -Value $newcontent -NoNewline
        Write-Output "Replaced MajMinPatchComma in $file"
   }
}

# Update maj.min.patch.build versions with commas (e.g. 10, 4, 0, 0)
foreach ($file in $majminpatchCommaSpaceFiles) {
   $content = Get-Content -Raw $file

   if ($content -match $majminpatchbuildCommaRegex) {
        Write-Output "MajMinPatchBuildComma Match found in $file"

        $newcontent = $content -replace $majminpatchbuildCommaRegex, $majminpatchbuildComma
        Set-Content -Path $file -Value $newcontent -NoNewline
        Write-Output "Replaced MajMinPatchBuildComma in $file"
   }
}

# Update configversionstr (e.g. 010030)
foreach ($file in $configverFiles) {
   $content = Get-Content -Raw $file

   if ($content -match $configverRegex) {
        Write-Output "ConfigVersionStr Match found in $file"

        $newcontent = $content -replace $configverRegex, ("`${1}$configver`${2}")
        Set-Content -Path $file -Value $newcontent -NoNewline
        Write-Output "Replaced ConfigVersionStr in $file"
   }
}

# Update years (e.g. 2006-2026)
foreach ($file in $yearFiles) {
   $filename = $file.FullName
   $content = Get-Content -Raw $filename

   if ($content -match $yearRegex) {
        Write-Output "Year Match found in $filename"

        $newcontent = $content -replace $yearRegex, $year
        Set-Content -Path $filename -Value $newcontent -NoNewline
        Write-Output "Replaced Year in $filename"
   }
}

# Update the latest release in metainfo files
foreach ($file in $metainfoReleaseFiles) {
   $content = Get-Content -Raw $file

   if ($content -match $metainfoReleaseRegex) {
        Write-Output "Metainfo Release Version Match found in $file"

        $newcontent = $content -replace $metainfoReleaseRegex, ("`${1}$majminpatch`${2}")
        Set-Content -Path $file -Value $newcontent -NoNewline
        Write-Output "Replaced Metainfo Release Version in $file"
   }
}

# Update the version recorded in the committed cvar documentation
foreach ($file in $cvardocFiles) {
   $content = Get-Content -Raw $file

   if ($content -match $cvardocVersionRegex) {
        Write-Output "Cvardoc Version Match found in $file"

        $newcontent = $content -replace $cvardocVersionRegex, ("`${1}$majminpatch`${2}")
        Set-Content -Path $file -Value $newcontent -NoNewline
        Write-Output "Replaced Cvardoc Version in $file"
   }

   if ($content -match $cvardocConfigverRegex) {
        Write-Output "Cvardoc Configver Match found in $file"

        $content = Get-Content -Raw $file
        $newcontent = $content -replace $cvardocConfigverRegex, ("`${1}$configver`${2}")
        Set-Content -Path $file -Value $newcontent -NoNewline
        Write-Output "Replaced Cvardoc Configver in $file"
   }
}
