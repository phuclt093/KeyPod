#!/usr/bin/env python3
"""
Trình tự kiểm tra & tự cập nhật cho KeyPod trên Linux (0 phụ thuộc ngoài).
- Kiểm tra GitHub Releases: https://api.github.com/repos/phuclt093/KeyPod/releases/latest
- Tải gói .deb khớp kiến trúc (amd64/arm64) vào thư mục tạm.
- Cài đặt một chạm qua pkexec apt-get install -y (postinst của KeyPod sẽ tự mở lại KeyPod mới).
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Callable, Dict, List, Optional, Tuple

DEFAULT_REPO = os.environ.get("KEYPOD_UPDATE_REPO", "phuclt093/KeyPod")
FALLBACK_MANIFEST_URL = os.environ.get("KEYPOD_UPDATE_MANIFEST_URL", "https://keypod.pages.dev/update.json")
DOWNLOAD_PAGE = "https://keypod.pages.dev/download.html"
CHECK_INTERVAL_SEC = 24 * 60 * 60


def get_current_version() -> str:
    here = Path(__file__).resolve().parent
    for candidate in (here / "VERSION", here.parent.parent / "VERSION"):
        try:
            if candidate.is_file():
                txt = candidate.read_text(encoding="utf-8").strip()
                if txt:
                    return txt.lstrip("vV")
        except OSError:
            pass
    try:
        out = subprocess.check_output(
            ["dpkg-query", "-W", "-f=${Version}", "keypod"],
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=2,
        ).strip()
        if out:
            return out.split("-", 1)[0].lstrip("vV")
    except Exception:
        pass
    return "1.0.14"


def normalize_version(raw: str) -> Tuple[int, int, int, str]:
    cleaned = str(raw or "").strip().lstrip("vV").split("+", 1)[0]
    parts_pre = cleaned.split("-", 1)
    core = parts_pre[0]
    pre = parts_pre[1] if len(parts_pre) > 1 else ""
    nums: List[int] = []
    for tok in core.split("."):
        m = re.match(r"(\d+)", tok)
        nums.append(int(m.group(1)) if m else 0)
    while len(nums) < 3:
        nums.append(0)
    return (nums[0], nums[1], nums[2], pre)


def compare_versions(a: str, b: str) -> int:
    va = normalize_version(a)
    vb = normalize_version(b)
    if va[:3] != vb[:3]:
        return 1 if va[:3] > vb[:3] else -1
    if va[3] == vb[3]:
        return 0
    if not va[3]:
        return 1
    if not vb[3]:
        return -1
    return 1 if va[3] > vb[3] else -1


def detect_deb_arch() -> str:
    try:
        out = subprocess.check_output(
            ["dpkg", "--print-architecture"],
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=2,
        ).strip()
        if out:
            return out
    except Exception:
        pass
    mach = os.uname().machine.lower()
    if mach in ("aarch64", "arm64"):
        return "arm64"
    return "amd64"


def select_linux_deb_asset(assets: List[Dict], arch: Optional[str] = None) -> Optional[Dict]:
    target_arch = (arch or detect_deb_arch()).lower()
    candidates = [
        a for a in (assets or [])
        if isinstance(a, dict) and a.get("name") and a.get("browser_download_url")
    ]
    for pred in (
        lambda n: n.endswith(".deb") and target_arch in n,
        lambda n: n.endswith(".deb") and "all" in n,
        lambda n: n.endswith(".deb"),
    ):
        for a in candidates:
            if pred(str(a["name"]).lower()):
                return {
                    "name": str(a["name"]),
                    "size": int(a.get("size") or 0),
                    "download_url": str(a["browser_download_url"]),
                }
    return None


def _meta_path() -> Path:
    base = Path(os.environ.get("XDG_CACHE_HOME", str(Path.home() / ".cache"))) / "keypod"
    base.mkdir(parents=True, exist_ok=True)
    return base / "updater.json"


def load_meta() -> Dict:
    try:
        return json.loads(_meta_path().read_text(encoding="utf-8"))
    except Exception:
        return {}


def save_meta(patch: Dict) -> None:
    try:
        cur = load_meta()
        cur.update(patch)
        _meta_path().write_text(json.dumps(cur, indent=2), encoding="utf-8")
    except OSError:
        pass


def should_background_check() -> bool:
    if os.environ.get("KEYPOD_DISABLE_AUTO_UPDATE") == "1":
        return False
    last = float(load_meta().get("last_check", 0) or 0)
    return (time.time() - last) >= CHECK_INTERVAL_SEC


def _fetch_json(url: str, user_agent: str, accept: str, timeout: float) -> Dict:
    req = urllib.request.Request(
        url,
        headers={
            "Accept": accept,
            "User-Agent": user_agent,
        },
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8"))


def fetch_latest_release(
    repo: str = DEFAULT_REPO,
    current_version: Optional[str] = None,
    arch: Optional[str] = None,
    timeout: float = 10.0,
    fallback_url: Optional[str] = FALLBACK_MANIFEST_URL,
) -> Dict:
    cur = current_version or get_current_version()
    ua = f"KeyPod/{cur}"
    gh_url = f"https://api.github.com/repos/{repo}/releases/latest"
    data = None
    last_err: Optional[Exception] = None
    try:
        data = _fetch_json(gh_url, ua, "application/vnd.github+json", timeout)
    except Exception as exc:
        last_err = exc
        if fallback_url:
            try:
                data = _fetch_json(fallback_url, ua, "application/json", timeout)
            except Exception as fb_exc:
                last_err = fb_exc

    if not isinstance(data, dict):
        raise RuntimeError(f"Không kết nối được máy chủ cập nhật: {last_err}")

    tag = str(data.get("tag_name") or data.get("version") or "").strip()
    latest = tag.lstrip("vV")
    if not latest:
        raise RuntimeError("Không đọc được phiên bản phát hành mới nhất.")

    asset = select_linux_deb_asset(data.get("assets") or [], arch=arch)
    body = str(data.get("body") or data.get("notes") or "").strip()
    if len(body) > 450:
        body = body[:450].rstrip() + "…"

    return {
        "current_version": cur,
        "latest_version": latest,
        "tag_name": tag if tag.lower().startswith("v") else f"v{latest}",
        "update_available": compare_versions(latest, cur) > 0,
        "release_url": str(data.get("html_url") or DOWNLOAD_PAGE),
        "release_notes": body,
        "asset": asset,
    }


def download_deb(
    asset: Dict,
    on_progress: Optional[Callable[[int, int], None]] = None,
    timeout: float = 120.0,
) -> Path:
    name = re.sub(r"[^a-zA-Z0-9._-]", "_", os.path.basename(asset["name"]))
    dest_dir = Path(tempfile.gettempdir()) / "keypod-updates"
    dest_dir.mkdir(parents=True, exist_ok=True)
    dest = dest_dir / name
    part = dest.with_suffix(dest.suffix + ".part")

    req = urllib.request.Request(
        asset["download_url"],
        headers={"User-Agent": "KeyPod-Updater"},
    )
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        total = int(resp.headers.get("Content-Length") or asset.get("size") or 0)
        received = 0
        with open(part, "wb") as f:
            while True:
                chunk = resp.read(65536)
                if not chunk:
                    break
                f.write(chunk)
                received += len(chunk)
                if on_progress:
                    on_progress(received, total)

    size = part.stat().st_size
    if size <= 0 or (total > 0 and size < total * 0.95):
        part.unlink(missing_ok=True)
        raise RuntimeError("Gói .deb tải về không đầy đủ.")
    part.replace(dest)
    return dest


def install_deb(deb_path: Path) -> Tuple[bool, str]:
    """Cài đặt gói .deb qua pkexec apt-get install (GUI nhập mật khẩu chuẩn). Fallback xdg-open."""
    if shutil.which("pkexec"):
        try:
            proc = subprocess.run(
                ["pkexec", "apt-get", "install", "-y", str(deb_path)],
                capture_output=True,
                text=True,
                timeout=300,
            )
            if proc.returncode == 0:
                return True, "Cài đặt thành công! KeyPod mới đang khởi động lại."
            # Chỉ mã 126 mới là người dùng chủ động bấm Hủy hộp thoại mật khẩu Polkit;
            # mã 127 (thiếu auth agent / ngoài desktop session) hoặc lỗi khác → fallback mở trình cài gói GUI
            if proc.returncode == 126:
                return False, "Bạn đã hủy xác thực cài đặt."
        except Exception:
            pass

    if shutil.which("xdg-open"):
        subprocess.Popen(["xdg-open", str(deb_path)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return False, f"Đã mở tệp cài đặt {deb_path.name}. Hãy bấm Install trong trình cài gói."
    return False, f"Đã tải tệp cài đặt tại {deb_path}. Chạy: sudo apt install '{deb_path}'"


def open_download_page(url: str = DOWNLOAD_PAGE) -> None:
    if shutil.which("xdg-open"):
        subprocess.Popen(["xdg-open", url], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
