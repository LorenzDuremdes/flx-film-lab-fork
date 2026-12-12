; Post-Analog Film Lab's installer for Windows (Inno Setup 7). tools\pc\package.cmd
; builds it from dist\FLX Film Lab once the app is installed there:
;   ISCC /DAppVersion=2.4.0.1 tools\pc\installer.iss
;
; The app was FLX Film Lab DNG up to 2.3.0.1. The installer keeps that
; version's AppId, so it updates an installation of it in place (in the
; folder it has) and replaces its shortcuts with ones under the new name.

#ifndef AppVersion
  #define AppVersion "2.4.0.1"
#endif
#ifdef LensPreview
  #define AppName "Post-Analog Film Lab Lens Preview"
  #define FormerName "FLX Film Lab Lens Preview"
  #define InstallerId "{{3196D33A-F6CA-45A9-94EF-18222CC52E6F}"
#else
  #define AppName "Post-Analog Film Lab"
  #define FormerName "FLX Film Lab DNG"
  #define InstallerId "{{06D859FF-5D9A-4C96-9D69-5FC91C8997FA}"
#endif
#define AppExe "FLXFilmLab.exe"

[Setup]
AppId={#InstallerId}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Post-Analog Photography
AppCopyright=Post-Analog Film Lab and FLX Film Lab contributors. GPL-3.0.
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=commandline dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1809, the oldest Qt 6 runs on
MinVersion=10.0.17763
SourceDir=..\..
OutputDir=dist
OutputBaseFilename={#AppName} {#AppVersion} Setup
SetupIconFile=app\flx.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ChangesAssociations=no
CloseApplications=yes
RestartApplications=no
; the object model comes as a zip (below)
ArchiveExtraction=full

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
; The depth model is not offered here: the depth-map blur is experimental,
; off until Settings > Lenses > Experimental turns it on, and then the Lens
; panel offers the download (app\DepthModel.cpp).
; The object model, for brush focus masks' Find object: 805 MB, so not in
; the installer; the brush's panel offers the same download
; (app\DepthModel.cpp, ModelDownload::objectModel).
Name: "objectmodel"; Description: "Download the object selection model SAM 2.1 (Segment Anything Model 2.1, Hiera Large, by Meta) during installation. With this model, the Find object option of a brush focus mask selects the object under a stroke automatically, along the object's own outline. The download is approx. 805 MB and unpacks to approx. 870 MB. This step is optional, because the brush panel offers the same download when Find object is first used."; GroupDescription: "Automatic object selection (optional):"; Flags: unchecked

[Files]
Source: "dist\FLX Film Lab\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; SAM 2.1 (Hiera large; Meta, Apache 2.0) as samexporter exports it, the zip
; AnyLabeling publishes (encoder, decoder, config.yaml), at the revision and
; with the SHA-256 app\DepthModel.cpp names, unpacked where the app looks
; first (app\DocumentObjects.cpp). ExternalSize is what it unpacks to.
Source: "https://huggingface.co/vietanhdev/segment-anything-2.1-onnx-models/resolve/6a3ac868340a3196a349050a6efae22a5acc0330/sam2.1_hiera_large_20260221.zip"; \
    DestDir: "{app}\models\sam2.1-hiera-large"; DestName: "sam2.1_hiera_large_20260221.zip"; ExternalSize: 868970988; \
    Hash: "07c8a5e445414529f0120f5d1c5699f3a70c38b217c249d699fa1308ef1645af"; \
    Tasks: objectmodel; Flags: external download extractarchive ignoreversion

[InstallDelete]
; the shortcuts of the former name
Type: files; Name: "{autoprograms}\{#FormerName}.lnk"
Type: files; Name: "{autodesktop}\{#FormerName}.lnk"

[UninstallDelete]
; what the object model's zip unpacked to
Type: filesandordirs; Name: "{app}\models\sam2.1-hiera-large"

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
