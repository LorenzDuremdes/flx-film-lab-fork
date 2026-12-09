; FLX Film Lab's installer for Windows (Inno Setup 7). tools\pc\package.cmd
; builds it from dist\FLX Film Lab once the app is installed there:
;   ISCC /DAppVersion=2.3.0.7 tools\pc\installer.iss
;
; The DNG build has its own install directory and Start menu shortcut.

#ifndef AppVersion
  #define AppVersion "2.3.0.7"
#endif
#ifdef LensPreview
  #define AppName "FLX Film Lab Lens Preview"
  #define InstallerId "{{3196D33A-F6CA-45A9-94EF-18222CC52E6F}"
#else
  #define AppName "FLX Film Lab DNG"
  #define InstallerId "{{06D859FF-5D9A-4C96-9D69-5FC91C8997FA}"
#endif
#define AppExe "FLXFilmLab.exe"

[Setup]
AppId={#InstallerId}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=FLX Film Lab DNG fork
AppCopyright=FLX Film Lab contributors. GPL-3.0.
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
; The depth model is not in the installer: 1.3 GB, and only the lens's
; Sharp area from a depth map uses it. The Lens panel offers the same
; download where the model is missing (app\DepthModel.cpp).
Name: "depthmodel"; Description: "Download the depth model now (1.3 GB). Without it the Lens panel offers the download when a depth map is first wanted."; GroupDescription: "Depth maps for the lens blur:"; Flags: unchecked
; The object model, for brush focus masks' Find object: 805 MB, so not in
; the installer either; the brush's panel offers the same download
; (app\DepthModel.cpp, ModelDownload::objectModel).
Name: "objectmodel"; Description: "Download the object model now (805 MB). Without it the brush's panel offers the download when Find object is first wanted."; GroupDescription: "Find object for brush focus masks:"; Flags: unchecked

[Files]
Source: "dist\FLX Film Lab\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; MoGe-2 (ViT-L, with normals) as its authors exported it to ONNX, the
; revision, size and SHA-256 app\DepthModel.cpp names; the app looks for it
; here first (app\DepthSwitch.h).
Source: "https://huggingface.co/Ruicheng/moge-2-vitl-normal-onnx/resolve/1c02388b024dd34da413e1a934d7a941785f1460/model.onnx"; \
    DestDir: "{app}\models"; DestName: "moge-2-vitl-normal.onnx"; ExternalSize: 1324265014; \
    Hash: "afbc4ccc3450298f3afb35b90f015f4c4f552dea21dc6470d5f7b78b77e2d751"; \
    Tasks: depthmodel; Flags: external download ignoreversion
; SAM 2.1 (Hiera large; Meta, Apache 2.0) as samexporter exports it, the zip
; AnyLabeling publishes (encoder, decoder, config.yaml), at the revision and
; with the SHA-256 app\DepthModel.cpp names, unpacked where the app looks
; first (app\DocumentObjects.cpp). ExternalSize is what it unpacks to.
Source: "https://huggingface.co/vietanhdev/segment-anything-2.1-onnx-models/resolve/6a3ac868340a3196a349050a6efae22a5acc0330/sam2.1_hiera_large_20260221.zip"; \
    DestDir: "{app}\models\sam2.1-hiera-large"; DestName: "sam2.1_hiera_large_20260221.zip"; ExternalSize: 868970988; \
    Hash: "07c8a5e445414529f0120f5d1c5699f3a70c38b217c249d699fa1308ef1645af"; \
    Tasks: objectmodel; Flags: external download extractarchive ignoreversion

[UninstallDelete]
; what the object model's zip unpacked to
Type: filesandordirs; Name: "{app}\models\sam2.1-hiera-large"

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
