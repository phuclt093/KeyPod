; Kịch bản bộ cài nhấp đúp trực quan cho Windows (Inno Setup 6+)
; Tạo file: dist\KeyPod-Setup-<version>.exe
; Hỗ trợ cài KHÔNG CẦN quyền Admin, tự khởi động cùng Windows, gỡ cài đặt sạch sẽ.

#ifndef AppVersion
  #define AppVersion "1.0.14"
#endif

[Setup]
AppId={{8D6B4F9E-4B13-4E2A-9F70-7C8A6D5E3F12}
AppName=KeyPod
AppVersion={#AppVersion}
AppVerName=KeyPod {#AppVersion} — Bộ gõ tiếng Việt
AppPublisher=KeyPod Contributors (MIT License)
AppPublisherURL=https://github.com/phuclt093/KeyPod
DefaultDirName={autopf}\KeyPod
DefaultGroupName=KeyPod
AllowNoIcons=yes
LicenseFile=..\..\LICENSE
OutputDir=..\..\dist
OutputBaseFilename=KeyPod-Setup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
AppMutex=KeyPodSingleInstanceMutex
CloseApplications=yes
SetupIconFile=..\..\platform\windows\keypod.ico
UninstallDisplayName=KeyPod — Bộ gõ tiếng Việt
UninstallDisplayIcon={app}\KeyPod.exe

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
english.WelcomeLabel1=Chào mừng bạn đến với trình cài đặt KeyPod
english.WelcomeLabel2=KeyPod là bộ gõ tiếng Việt mã nguồn mở miễn phí (giấy phép MIT), gọn nhẹ và chạy hoàn toàn ngoại tuyến.%n%nHỗ trợ Telex, VNI, Unicode, TCVN3, VNI-Windows và tự động khôi phục từ tiếng Anh.%n%nBấm Next để tiếp tục cài đặt.
english.FinishedHeadingLabel=Cài đặt KeyPod hoàn tất!
english.FinishedLabel=KeyPod đã sẵn sàng trên máy tính của bạn. Biểu tượng chữ V (Tiếng Việt) / E (Tiếng Anh) sẽ hiện ở góc phải thanh tác vụ.
english.TaskAutoStart=Tự động khởi động KeyPod khi mở Windows (khuyên dùng)
english.TaskDesktop=Tạo biểu tượng KeyPod ngoài màn hình nền (Desktop)
english.LaunchNow=Khởi chạy KeyPod ngay bây giờ

[Tasks]
Name: "autostart"; Description: "{cm:TaskAutoStart}"; GroupDescription: "Tùy chọn khởi động:"; Flags: checkedonce
Name: "desktopicon"; Description: "{cm:TaskDesktop}"; GroupDescription: "Biểu tượng lối tắt:"; Flags: unchecked

[Files]
Source: "..\..\build-win\Release\KeyPod.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\KeyPod — Bộ gõ tiếng Việt"; Filename: "{app}\KeyPod.exe"
Name: "{group}\Gỡ cài đặt KeyPod"; Filename: "{uninstallexe}"
Name: "{autodesktop}\KeyPod"; Filename: "{app}\KeyPod.exe"; Tasks: desktopicon

[Registry]
; Tự khởi động cùng Windows cho tài khoản hiện tại (không cần quyền Admin), mở ẩn xuống khay
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "KeyPod"; ValueData: """{app}\KeyPod.exe"" --background"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\KeyPod.exe"; Description: "{cm:LaunchNow}"; Flags: nowait postinstall skipifsilent runasoriginaluser
Filename: "{app}\KeyPod.exe"; Parameters: "--background"; Flags: nowait postinstall skipifnotsilent runasoriginaluser
