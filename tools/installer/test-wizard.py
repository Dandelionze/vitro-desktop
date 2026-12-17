"""Drive the real Inno wizard. By default cancel before any files are installed."""
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import subprocess
import sys
import time

ui = c.WinDLL("user32")
callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
ui.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
ui.PostMessageW.argtypes = ui.SendMessageW.argtypes
ui.EnumChildWindows.argtypes = [w.HWND, callback, w.LPARAM]


def controls(parent=None):
    items = []

    @callback
    def collect(hwnd, _):
        if ui.IsWindowVisible(hwnd):
            name = c.create_unicode_buffer(256)
            ui.GetClassNameW(hwnd, name, len(name))
            title = c.create_unicode_buffer(512)
            ui.GetWindowTextW(hwnd, title, len(title))
            items.append((hwnd, name.value, title.value.replace("&", "")))
        return True

    ui.EnumChildWindows(parent, collect, 0)
    return items


def wait_for(check, timeout=20):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(0.1)
    raise TimeoutError("Wizard did not reach expected state")


def wizard():
    return next((h for h, cls, text in controls()
                 if cls == "TWizardForm" and "Vitro Desktop" in text), None)


def find(label):
    return next((h for h, _, text in controls(window) if label in text), None)


def action(label):
    return next((h for h, cls, text in controls(window)
                 if cls == "TNewButton" and text.startswith(label)), None)


def click(hwnd):
    if not ui.PostMessageW(hwnd, 0x00F5, 0, 0):  # BM_CLICK
        raise RuntimeError("Cannot click wizard control")


def review(label, next_label, document):
    box = wait_for(lambda: find(label))
    button = wait_for(lambda: action(next_label))
    if ui.IsWindowEnabled(button) or ui.SendMessageW(box, 0x00F0, 0, 0):
        raise RuntimeError("Consent must be off by default")
    viewer = next(h for h, cls, _ in controls(window) if "richedit" in cls.lower())
    body = c.create_unicode_buffer(32000)
    ui.SendMessageW(viewer, 0x000D, len(body), c.addressof(body))
    expected = Path(__file__).with_name(document).read_text(encoding="utf-8")
    if body.value.splitlines() != expected.rstrip().splitlines():
        raise RuntimeError(f"Incorrect agreement text: {body.value[:50]!r}")
    for enabled in [True, False, True]:
        click(box)
        wait_for(lambda: bool(ui.IsWindowEnabled(button)) == enabled)
    click(button)


setup = sys.argv[1]
language = sys.argv[2]
install = sys.argv[3:] == ["--install"]
if wizard():
    raise RuntimeError("Close other Vitro installers first")
proc = subprocess.Popen([setup, "/SP-", "/NORESTART", "/LAUNCH=0", "/LANG=" + language])
window = wait_for(wizard)
try:
    zh = language == "zh"
    suffix = ".txt" if zh else ".en.txt"
    next_text = "下一步" if zh else "Next"
    review("我已阅读并同意" if zh else "I have read and agree", next_text, "user-agreement" + suffix)
    review("我已阅读并知悉" if zh else "I have read and acknowledge", next_text, "privacy-policy" + suffix)
    trust = wait_for(lambda: find("我同意临时信任" if zh else "I agree to temporarily trust"))
    if ui.SendMessageW(trust, 0x00F0, 0, 0) or not ui.IsWindowEnabled(action(next_text)):
        raise RuntimeError("Notification trust must be optional and off by default")
    click(action(next_text))
    wait_for(lambda: find("选择安装位置" if zh else "Select Destination Location"))
    wait_for(lambda: find("浏览" if zh else "Browse"))
    click(action(next_text))
    wait_for(lambda: find("选择附加任务" if zh else "Select Additional Tasks"))
    print(f"Verified both agreement pages ({language})", flush=True)
    click(action(next_text))
    button = wait_for(lambda: action("安装" if zh else "Install"))
    if install:
        click(button)
        finish = wait_for(lambda: action("完成" if zh else "Finish"), 120)
        click(finish)
        if proc.wait(timeout=30):
            raise RuntimeError("Installation failed")
finally:
    if not install and proc.poll() is None:
        ui.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE
        def confirm():
            for dialog, cls, title in controls():
                if cls in ("#32770", "TNewMessageBox") and title in ("Exit Setup", "退出安装"):
                    return next((h for h, _, text in controls(dialog)
                                 if text.startswith(("Yes", "是"))), None)
            return proc.poll() is not None
        answer = wait_for(confirm, 5)
        if answer is not True:
            click(answer)
        proc.wait(timeout=10)
