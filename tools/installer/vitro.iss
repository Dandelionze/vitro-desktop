#include "product.g.iss"

[Setup]
AppId={#ProductInstallerId}
AppName={#ProductDisplayName}
AppVersion={#AppVersion}
#if Copy(AppVersion, 1, 2) == "0."
AppVerName={#ProductDisplayName} {#AppVersion} Preview
#endif
VersionInfoVersion={#AppVersion}.0
AppPublisher={#ProductPublisher}
VersionInfoCompany={#ProductCompany}
AppPublisherURL=https://github.com/shiyi-0x7f/vitro-desktop
DefaultDirName={localappdata}\Programs\{#ProductDisplayName}
DisableDirPage=no
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
SetupIconFile=..\..\assets\vitro.ico
UninstallDisplayIcon={app}\{#ProductCoreExecutable}
WizardStyle=modern
OutputDir=..\..\dist
OutputBaseFilename={#ProductProductName}-{#AppVersion}-win-x64-Setup
Compression=lzma2/fast
SolidCompression=yes
RestartApplications=no

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "zh"; MessagesFile: "compiler:Default.isl,zh.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "NotificationIdentity.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "TrustNotifications.ps1"; Flags: dontcopy
Source: "..\..\dist\notification-identity\Notifications.cer"; Flags: dontcopy
Source: "..\..\dist\notification-identity\Notifications.msix"; Flags: dontcopy
Source: "user-agreement.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "privacy-policy.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "user-agreement.en.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "privacy-policy.en.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\dist\Vitro\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Registry]
Root: HKCU; Subkey: "Software\Vitro Desktop"; ValueType: string; ValueName: "InstallDir"; ValueData: "{app}"; Flags: uninsdeletevalue uninsdeletekeyifempty

[Icons]
Name: "{userprograms}\Vitro Desktop"; Filename: "{app}\{#ProductCoreExecutable}"; AppUserModelID: "{#ProductAppId}"
Name: "{userdesktop}\Vitro Desktop"; Filename: "{app}\{#ProductCoreExecutable}"; Tasks: desktopicon; AppUserModelID: "{#ProductAppId}"

[Run]
Filename: "{app}\{#ProductCoreExecutable}"; Description: "{cm:LaunchProgram,Vitro Desktop}"; Flags: nowait postinstall skipifsilent; Check: ShouldOfferLaunch

[CustomMessages]
zh.TrustTitle=实时 Windows 通知（可选）
zh.TrustNote=选择是否让 Vitro 在任务栏显示 Windows 通知。
zh.TrustDetails=勾选后将请求管理员许可，临时将自签名证书加入本机“受信任人”，对本机所有用户生效。仅用于注册当前用户的通知身份包，注册结束即移除本次信任。不会加入根证书库。%n%nWindows 仍会单独控制通知访问权限。授权后，Vitro 在本机处理已启用来源的通知和角标。跳过此项可使用其他功能，升级时跳过将停用原有集成。%n%n仅在你信任安装包来源时勾选。
zh.TrustCheck=我同意临时信任该证书并启用实时通知(&N)
zh.TrustFailed=实时通知未能配置。请检查管理员授权和包注册状态。其他功能仍可使用。
en.TrustTitle=Real-time Windows notifications (optional)
en.TrustNote=Choose whether Vitro should show Windows notifications in the bar.
en.TrustDetails=With your approval, Setup requests administrator access to temporarily trust this self-signed certificate in Trusted People for all users. Setup removes this temporary trust after registering the notification package for your account. It does not add a trusted root.%n%nWindows controls notification access separately. Vitro processes notifications and badges locally for enabled sources. Skipping this step disables the integration, including on upgrade. Other features still work.%n%nOnly proceed if you trust the source of this installer.
en.TrustCheck=I agree to temporarily trust this certificate and enable notifications (&N)
en.TrustFailed=Notification setup failed. Check administrator approval and package registration. Other features are still available.
zh.TermsTitle=用户协议
zh.TermsCheck=我已阅读并同意《Vitro 桌面用户协议》(&A)
zh.PrivacyTitle=隐私政策
zh.PrivacyCheck=我已阅读并知悉《Vitro 桌面隐私政策》(&P)
zh.Review=请阅读下方全文，勾选确认后继续。你也可以取消安装。
en.TermsTitle=User Agreement
en.TermsCheck=I have read and agree to the Vitro Desktop User Agreement (&A)
en.PrivacyTitle=Privacy Policy
en.PrivacyCheck=I have read and acknowledge the Vitro Desktop Privacy Policy (&P)
en.Review=Read the full text below. Check the box to proceed or cancel setup.
en.CleanupFailed=Could not clean up Windows integration. Close Vitro Desktop and retry.
zh.CleanupFailed=无法清理 Windows 启动项或服务，请关闭 Vitro 桌面后重试。

[Code]
var
  TermsPage, PrivacyPage: TOutputMsgMemoWizardPage;
  TermsCheck, PrivacyCheck, TrustCheck: TNewCheckBox;
  TrustPage: TOutputMsgMemoWizardPage;

function ShouldOfferLaunch(): Boolean;
begin
  Result := ExpandConstant('{param:LAUNCH|1}') <> '0';
end;

function InitializeSetup(): Boolean;
begin
  Result := not WizardSilent;
  if not Result then
    Log('Interactive agreement review is required.');
end;

procedure RefreshConsent(PageID: Integer);
begin
  if PageID = TermsPage.ID then
    WizardForm.NextButton.Enabled := TermsCheck.Checked
  else if PageID = PrivacyPage.ID then
    WizardForm.NextButton.Enabled := TermsCheck.Checked and PrivacyCheck.Checked;
end;

procedure ConsentChanged(Sender: TObject);
begin
  RefreshConsent(WizardForm.CurPageID);
end;

procedure AddDocument(AfterID: Integer; Key, FileName: String;
  var Page: TOutputMsgMemoWizardPage; var Box: TNewCheckBox);
var
  Content: AnsiString;
begin
  ExtractTemporaryFile(FileName);
  if not LoadStringFromFile(ExpandConstant('{tmp}\') + FileName, Content) or (Content = '') then
    RaiseException('Cannot read ' + FileName);
  Page := CreateOutputMsgMemoPage(AfterID, CustomMessage(Key + 'Title'),
    CustomMessage('Review'), '', '');
  Page.RichEditViewer.Lines.Text := UTF8Decode(Content);
  Page.RichEditViewer.Height := Page.SurfaceHeight - ScaleY(34);
  Box := TNewCheckBox.Create(Page);
  Box.Parent := Page.Surface;
  Box.Top := Page.SurfaceHeight - ScaleY(28);
  Box.Width := Page.SurfaceWidth;
  Box.Height := ScaleY(26);
  Box.Caption := CustomMessage(Key + 'Check');
  Box.Checked := False;
  Box.OnClick := @ConsentChanged;
end;

procedure InitializeWizard();
var
  Suffix: String;
begin
  if ActiveLanguage = 'zh' then
    Suffix := '.txt'
  else
    Suffix := '.en.txt';
  AddDocument(wpWelcome, 'Terms', 'user-agreement' + Suffix, TermsPage, TermsCheck);
  AddDocument(TermsPage.ID, 'Privacy', 'privacy-policy' + Suffix, PrivacyPage, PrivacyCheck);
  TrustPage := CreateOutputMsgMemoPage(PrivacyPage.ID, CustomMessage('TrustTitle'),
    CustomMessage('TrustNote'), '', '');
  TrustPage.RichEditViewer.Lines.Text := CustomMessage('TrustDetails') + #13#10#13#10 +
    'CN=Vitro Desktop Notifications' + #13#10 + 'SHA-256' + #13#10 + '{#CertificateHash}';
  TrustPage.RichEditViewer.Height := TrustPage.SurfaceHeight - ScaleY(38);
  TrustCheck := TNewCheckBox.Create(TrustPage);
  TrustCheck.Parent := TrustPage.Surface;
  TrustCheck.Top := TrustPage.SurfaceHeight - ScaleY(32);
  TrustCheck.Width := TrustPage.SurfaceWidth;
  TrustCheck.Height := ScaleY(30);
  TrustCheck.Caption := CustomMessage('TrustCheck');
  TrustCheck.Checked := False;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  RefreshConsent(CurPageID);
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := ((CurPageID <> TermsPage.ID) or TermsCheck.Checked) and
    ((CurPageID <> PrivacyPage.ID) or (TermsCheck.Checked and PrivacyCheck.Checked));
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not (TermsCheck.Checked and PrivacyCheck.Checked) then
  begin
    Result := CustomMessage('Review');
  end;
end;

function ConfigureNotifications(Enable: Boolean): Boolean;
var
  Code: Integer;
  Params: String;
begin
  if Enable then
  begin
    ExtractTemporaryFile('NotificationIdentity.ps1');
    ExtractTemporaryFile('TrustNotifications.ps1');
    ExtractTemporaryFile('Notifications.cer');
    ExtractTemporaryFile('Notifications.msix');
    Params := ExpandConstant('-File "{tmp}\NotificationIdentity.ps1" -Action Enable -InstallDir "{app}"') +
      ' -CertificateHash {#CertificateHash} -PackageHash {#PackageHash}';
  end
  else
    Params := ExpandConstant('-File "{app}\NotificationIdentity.ps1" -Action Remove -InstallDir "{app}"');
  Result := Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
    '-NoProfile -NonInteractive -ExecutionPolicy Bypass ' + Params,
    '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    if not ConfigureNotifications(TrustCheck.Checked) then
    begin
      if TrustCheck.Checked then
        if not ConfigureNotifications(False) then
          Log('Previous notification identity could not be removed.');
      MsgBox(CustomMessage('TrustFailed'), mbError, MB_OK);
    end;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Code: Integer;
begin
  if CurUninstallStep = usUninstall then
  begin
    if not ConfigureNotifications(False) then
    begin
      SuppressibleMsgBox(CustomMessage('CleanupFailed'), mbError, MB_OK, IDOK);
      Abort;
    end;
    if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      ExpandConstant('-NoProfile -ExecutionPolicy Bypass -File "{app}\Uninstall.ps1" -Confirmed -Quiet -IntegrationOnly'),
      '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
    begin
      SuppressibleMsgBox(CustomMessage('CleanupFailed'), mbError, MB_OK, IDOK);
      Abort;
    end;
  end;
end;
