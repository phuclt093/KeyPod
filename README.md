# KeyPod — Bộ gõ tiếng Việt mã nguồn mở đa nền tảng

**KeyPod** là bộ gõ tiếng Việt gọn nhẹ, hoạt động hoàn toàn ngoại tuyến (offline), viết mới 100% và phát hành theo giấy phép **MIT** — miễn phí vĩnh viễn cho cá nhân, sinh viên, doanh nghiệp và cơ quan nhà nước trên **Windows, Linux và macOS**.

## Cài đặt nhấp đúp trực quan (cho người dùng phổ thông)

| Hệ điều hành | File bộ cài | Cách cài đặt |
|---|---|---|
| **Windows 10/11** | `KeyPod-Setup-1.0.14.exe` *(hoặc `KeyPod-Portable-1.0.14.exe`)* | Nhấp đúp → **Next** → **Install** → **Finish** (không cần quyền Admin, tự tích sẵn *Khởi động cùng Windows*). |
| **macOS 12+ (Intel & Apple Silicon)** | `KeyPod-1.0.14-macOS.dmg` | Nhấp đúp file `.dmg` → kéo **KeyPod.app** vào thư mục **Applications** → mở lên và bật quyền *Accessibility* 1 lần. |
| **Ubuntu / Linux Mint / Debian** | `keypod_1.0.14_amd64.deb` | Nhấp đúp file `.deb` → bấm **Install (Cài đặt)** → mở **KeyPod** trong menu Ứng dụng → bấm **Kích hoạt bộ gõ IBus ngay**. |

## Tính năng chính
- **Kiểu gõ:** Telex & VNI đầy đủ, cho phép bỏ dấu tự do ở cuối từ, gõ `tuwong` → `tương`, `quow` → `quơ`, gõ lặp để hoàn tác (`aaa`→`aa`, `ww`→`w`, `ass`→`as`).
- **Đặt dấu chuẩn:** Tùy chọn kiểu mới (`oà, khoẻ, thuý`) hoặc kiểu cũ (`òa, khỏe, thúy`).
- **Tự động khôi phục từ tiếng Anh:** Kiểm tra cấu trúc âm tiết tiếng Việt, tự trả về từ gốc với các từ tiếng Anh phổ biến (`windows`, `software`, `browser`, `server`, `word`, `class`…). Nhấn `Esc` để khôi phục thủ công bất kỳ lúc nào.
- **Bảng mã:** Unicode dựng sẵn (NFC), TCVN3 (ABC), VNI-Windows + công cụ **Chuyển mã Clipboard** nhanh.
- **Bảng gõ tắt (Macro):** Hỗ trợ mở rộng từ viết tắt và tự giữ kiểu viết hoa (`vn` → `Việt Nam`, `VN` → `VIỆT NAM`).
- **Nhớ chế độ V/E theo từng ứng dụng** (Windows & macOS) + phím tắt đổi nhanh `Ctrl+Shift` / `Alt+Z`.
- **Tự khởi động cùng máy (Auto-start)** tích hợp sẵn trên cả 3 hệ điều hành (có thể bật/tắt ngay trong giao diện KeyPod).

---

## Tự đóng gói bộ cài từ mã nguồn

### Linux (`.deb` nhấp đúp)
```bash
make test
make deb
# Kết quả: dist/keypod_1.0.14_amd64.deb
```
*(Hoặc cài trực tiếp cho user hiện tại không cần sudo: `bash scripts/install-linux.sh`)*

### Windows (`KeyPod-Setup.exe` & `KeyPod-Portable.exe`)
Cần CMake + Visual Studio Build Tools (và Inno Setup 6 để tạo `KeyPod-Setup.exe`):
```powershell
.\scripts\build-windows.ps1 -Version 1.0.14
# Kết quả: dist\KeyPod-Setup-1.0.14.exe và dist\KeyPod-Portable-1.0.14.exe
```

### macOS (`KeyPod-macOS.dmg` Universal Intel + Apple Silicon)
```bash
bash scripts/build-macos.sh
# Kết quả: dist/KeyPod-1.0.14-macOS.dmg
```

### Tự động xuất bản cả 3 hệ điều hành qua GitHub Actions
Đẩy mã nguồn lên GitHub và tạo tag phiên bản (vd. `git tag v1.0.14 && git push origin v1.0.14`): GitHub Actions trong `.github/workflows/release.yml` sẽ tự động kiểm thử, đóng gói và đính kèm cả 3 bộ cài nhấp đúp lên trang **Releases**.

## Giấy phép
Phát hành dưới giấy phép [MIT License](LICENSE) — tự do sử dụng, sửa đổi và phân phối miễn phí.
