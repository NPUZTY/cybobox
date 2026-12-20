#!/usr/bin/env bash
set -euo pipefail

# 赛博鱼缸 · 0.2 秒免烧录 Lua 应用秒推工具（USB 串口 / Wi-Fi HTTP 双模自动路由）
# 用法:
#   ./firmware/push-lua.sh <file.lua> [--id ID] [--short 简称] [--name 名称] [--no-open] [--port PORT | --host IP]
#   ./firmware/push-lua.sh --list                     # 查看已装动态应用、内置可覆盖槽位与 DRAM/PSRAM
#   ./firmware/push-lua.sh --pull <id> [out.lua]      # 从主机拉取源码并还原 -- @id/... 元数据头
#   ./firmware/push-lua.sh --open <id>                # 立即唤醒主机并在屏幕打开指定应用
#   ./firmware/push-lua.sh --uninstall <id>           # 卸载独立 Lua 应用
#   ./firmware/push-lua.sh --restore <id>             # 恢复被热覆盖的内置应用为出厂 C++ 原生版

exec python3 - "$@" <<'PY'
import sys, os, re, glob, json, time, termios, select, argparse, urllib.request, urllib.parse

BUILTINS = {
    "aquarium", "nixie", "bikini", "flora", "aerospace", "cat",
    "seasons", "lyric", "galaxy", "fireworks", "wind", "album", "todo"
}

def find_serial_port(explicit_port=None):
    if explicit_port:
        return explicit_port if os.path.exists(explicit_port) else None
    for pat in ("/dev/cu.usbmodem*", "/dev/cu.usbserial*", "/dev/cu.wchusbserial*", "/dev/ttyACM*", "/dev/ttyUSB*"):
        matches = sorted(glob.glob(pat))
        if matches:
            return matches[0]
    return None

class SerialLink:
    def __init__(self, port):
        self.port = port
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = 0
        attrs[1] = 0
        attrs[2] = (termios.CS8 | termios.CREAD | termios.CLOCAL) & ~getattr(termios, "HUPCL", 0)
        attrs[3] = 0
        attrs[4] = termios.B115200
        attrs[5] = termios.B115200
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        termios.tcflush(self.fd, termios.TCIFLUSH)
        self.buf = b""

    def close(self):
        if self.fd is not None:
            try:
                os.close(self.fd)
            finally:
                self.fd = None

    def send_line(self, line):
        data = (line + "\n").encode("utf-8")
        off = 0
        while off < len(data):
            try:
                n = os.write(self.fd, data[off:])
                off += n
            except BlockingIOError:
                select.select([], [self.fd], [], 0.05)

    def wait_prefix(self, prefixes, timeout=4.0):
        t0 = time.monotonic()
        if isinstance(prefixes, str):
            prefixes = (prefixes,)
        while True:
            while b"\n" in self.buf:
                raw, self.buf = self.buf.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").strip("\r\n ")
                for pf in prefixes:
                    if line.startswith(pf):
                        return pf, line[len(pf):]
            rem = timeout - (time.monotonic() - t0)
            if rem <= 0:
                raise TimeoutError(f"串口等待响应超时 ({', '.join(prefixes)})")
            r, _, _ = select.select([self.fd], [], [], min(0.05, rem))
            if r:
                try:
                    chunk = os.read(self.fd, 4096)
                    if chunk:
                        self.buf += chunk
                except BlockingIOError:
                    pass

def http_json(host, path, post_data=None, timeout=8.0):
    url = f"http://{host}{path}"
    req = urllib.request.Request(url)
    data = urllib.parse.urlencode(post_data).encode("utf-8") if post_data is not None else None
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(req, data=data, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8"))

def parse_lua_headers(text, file_path):
    def tag(k):
        m = re.search(rf"^--\s*@{k}:\s*(.+)$", text, re.MULTILINE | re.IGNORECASE)
        return m.group(1).strip() if m else ""
    stem = re.sub(r"[^a-z0-9_]", "_", os.path.splitext(os.path.basename(file_path))[0].lower())
    raw_id = tag("id")
    if raw_id:
        app_id = raw_id
    elif stem in BUILTINS:
        app_id = stem
    elif stem.startswith("lua_"):
        app_id = stem[:22]
    else:
        app_id = ("lua_" + stem)[:22]
    return {
        "id": app_id,
        "short": tag("short"),
        "name": tag("name"),
        "ktip": tag("ktip"),
        "ptip": tag("ptip"),
        "stip": tag("stip"),
        "ver": tag("ver"),
    }

def main():
    ap = argparse.ArgumentParser(description="赛博鱼缸 0.2s 免烧录 Lua 推送工具 (USB 串口 / Wi-Fi 双模)")
    ap.add_argument("file", nargs="?", help="要推送的 .lua 文件路径")
    ap.add_argument("--id", help="指定应用 ID (内置 ID 可原地热覆盖，或 lua_xxx)")
    ap.add_argument("--short", help="桌面简称")
    ap.add_argument("--name", help="完整名称")
    ap.add_argument("--ktip", help="1 敲提示")
    ap.add_argument("--ptip", help="单击/2 敲提示")
    ap.add_argument("--stip", help="双击/3 敲提示")
    ap.add_argument("--ver", help="应用版本号 (例如 1.0.1)")
    ap.add_argument("--no-open", action="store_true", help="仅安装/更新并刷新缩略图，不立即切入全屏")
    ap.add_argument("--list", action="store_true", help="列出主机已安装与热覆盖的应用")
    ap.add_argument("--pull", metavar="ID", help="从主机导出指定 Lua 应用源码")
    ap.add_argument("--open", metavar="ID", help="在主机屏幕上打开指定应用")
    ap.add_argument("--uninstall", "--restore", dest="uninstall", metavar="ID", help="卸载独立 Lua 应用或恢复内置应用出厂 C++ 版")
    ap.add_argument("--port", help="指定 USB 串口设备 (例如 /dev/cu.usbmodem1101)")
    ap.add_argument("--host", help="强制走 Wi-Fi HTTP (例如 cyber-aquarium.local 或 192.168.4.1)")
    args = ap.parse_args()

    use_host = args.host
    port = None if use_host else find_serial_port(args.port)
    if not port and not use_host:
        use_host = "cyber-aquarium.local"

    t_start = time.monotonic()

    if args.list:
        if port:
            ser = SerialLink(port)
            try:
                ser.send_line("LUA_LIST")
                _, body = ser.wait_prefix("@LUA_LIST:", 4.0)
                d = json.loads(body)
                via = f"USB {port}"
            finally:
                ser.close()
        else:
            d = http_json(use_host, "/api/lua/list")
            via = f"HTTP {use_host}"
        items = d.get("items", [])
        builtins = d.get("builtins", [])
        print(f"📡 连接方式: {via} | 总应用: {d.get('totalCount')}/{d.get('maxTotal')} | 剩余 FFat: {d.get('freeKB')}KB"
              + (f" | DRAM: {d.get('freeDRAM')}KB | PSRAM: {d.get('freePSRAM')}KB" if 'freeDRAM' in d else ""))
        print("已挂载 Lua 应用:")
        if not items:
            print("  (空)")
        for it in items:
            tag = "[热覆盖内置]" if it.get("override") else "[独立动态]"
            act = " *当前*" if it.get("active") else ""
            print(f"  - {it['id']:16s} {tag} v{it.get('ver','1.0.0')} {it['shortName']} ({it['bytes']}B){act}")
        ov_ids = [b["id"] for b in builtins if b.get("overridden")]
        print(f"内置槽位 ({len(builtins)} 个): " + ", ".join(b["id"] + ("*" if b.get("overridden") else "") for b in builtins))
        if ov_ids:
            print("  注: 带 * 表示当前正被同名 Lua 热覆盖，可用 --restore <id> 一键恢复原生 C++ 版。")
        return

    if args.pull:
        target_id = args.pull.strip()
        if port:
            ser = SerialLink(port)
            try:
                ser.send_line(f"LUA_GET:{target_id}")
                _, body = ser.wait_prefix("@LUA_GET:", 4.0)
                d = json.loads(body)
            finally:
                ser.close()
        else:
            d = http_json(use_host, f"/api/lua/get?id={urllib.parse.quote(target_id)}")
        if not d.get("ok"):
            print(f"❌ 拉取失败: {d.get('msg')}", file=sys.stderr)
            sys.exit(1)
        out_path = args.file or f"{target_id}.lua"
        code = re.sub(r"^(?:--\s*@(?:id|short|name|ktip|ptip|stip|ver):.*\r?\n)*", "", d.get("code", ""))
        hdr = (
            f"-- @id: {d['id']}\n"
            f"-- @ver: {d.get('ver','1.0.0')}\n"
            f"-- @short: {d.get('shortName','')}\n"
            f"-- @name: {d.get('name','')}\n"
            f"-- @ktip: {d.get('kTip','')}\n"
            f"-- @ptip: {d.get('pTip','')}\n"
            f"-- @stip: {d.get('sTip','')}\n"
        )
        with open(out_path, "w", encoding="utf-8") as f:
            f.write(hdr + code)
        print(f"✅ 已导出 {d['id']} -> {out_path} ({len(code.encode('utf-8'))} B)")
        return

    if args.open:
        target_id = args.open.strip()
        if port:
            ser = SerialLink(port)
            try:
                ser.send_line(f"LUA_OPEN:{target_id}")
                _, body = ser.wait_prefix("@LUA_RES:", 4.0)
                d = json.loads(body)
            finally:
                ser.close()
        else:
            d = http_json(use_host, "/api/lua/open", {"id": target_id})
        if not d.get("ok"):
            print(f"❌ 打开失败: {d.get('msg')}", file=sys.stderr)
            sys.exit(1)
        print(f"📺 已打开应用: {target_id} ({time.monotonic() - t_start:.2f}s)")
        return

    if args.uninstall:
        target_id = args.uninstall.strip()
        if port:
            ser = SerialLink(port)
            try:
                ser.send_line(f"LUA_UNINSTALL:{target_id}")
                _, body = ser.wait_prefix("@LUA_RES:", 5.0)
                d = json.loads(body)
            finally:
                ser.close()
        else:
            d = http_json(use_host, "/api/lua/uninstall", {"id": target_id})
        if not d.get("ok"):
            print(f"❌ 操作失败: {d.get('msg')}", file=sys.stderr)
            sys.exit(1)
        print(f"🔄 已卸载/恢复出厂C++版: {target_id} ({time.monotonic() - t_start:.2f}s)")
        return

    if not args.file:
        ap.print_help()
        sys.exit(1)

    with open(args.file, "r", encoding="utf-8") as f:
        code = f.read()
    meta = parse_lua_headers(code, args.file)
    app_id = (args.id or meta["id"]).strip()
    short_name = (args.short if args.short is not None else meta["short"]).replace("\t", " ").strip()
    full_name = (args.name if args.name is not None else meta["name"]).replace("\t", " ").strip()
    k_tip = (args.ktip if args.ktip is not None else meta["ktip"]).replace("\t", " ").strip()
    p_tip = (args.ptip if args.ptip is not None else meta["ptip"]).replace("\t", " ").strip()
    s_tip = (args.stip if args.stip is not None else meta["stip"]).replace("\t", " ").strip()
    app_ver = (args.ver if args.ver is not None else meta["ver"]).replace("\t", " ").strip()
    open_flag = "0" if args.no_open else "1"

    raw_bytes = code.encode("utf-8")
    if port:
        ser = SerialLink(port)
        try:
            ser.send_line(f"LUA_BEGIN\t{app_id}\t{short_name}\t{full_name}\t{k_tip}\t{p_tip}\t{s_tip}\t{open_flag}\t{app_ver}")
            pf, body = ser.wait_prefix(("@LUA_READY:", "@LUA_RES:"), 4.0)
            if pf == "@LUA_RES:":
                d = json.loads(body)
                print(f"❌ 启动传输失败: {d.get('msg')}", file=sys.stderr)
                sys.exit(1)
            chunk_sz = 96
            for off in range(0, len(raw_bytes), chunk_sz):
                chunk = raw_bytes[off:off + chunk_sz]
                ser.send_line("LUA_HEX:" + chunk.hex())
                pf, body = ser.wait_prefix(("@LUA_ACK:", "@LUA_RES:"), 3.0)
                if pf == "@LUA_RES:":
                    d = json.loads(body)
                    print(f"❌ 传输失败: {d.get('msg')}", file=sys.stderr)
                    sys.exit(1)
            ser.send_line("LUA_COMMIT")
            _, body = ser.wait_prefix("@LUA_RES:", 8.0)
            d = json.loads(body)
        finally:
            ser.close()
        via = f"USB {port}"
    else:
        d = http_json(use_host, "/api/lua/install", {
            "id": app_id, "shortName": short_name, "name": full_name,
            "kTip": k_tip, "pTip": p_tip, "sTip": s_tip,
            "ver": app_ver, "code": code, "open": open_flag
        })
        via = f"HTTP {use_host}"

    elapsed = time.monotonic() - t_start
    if d.get("ok"):
        print(f"⚡ 秒级热推成功 ({elapsed:.2f}s via {via}): {app_id} ({len(raw_bytes)}B) -> 槽位 #{d.get('appIdx')}")
    else:
        print(f"❌ 编译/运行失败: {d.get('msg')}", file=sys.stderr)
        sys.exit(2)

if __name__ == "__main__":
    main()
PY
