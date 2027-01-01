"""离线测试：用模拟游戏走通 启动程序 -> 模块 -> 网页接口。不接触真实游戏和真实存档。"""
import concurrent.futures, json, math, os, re, shutil, socket, struct, subprocess, sys, tempfile, time, urllib.error, urllib.parse, urllib.request

R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp(prefix="nms-live-test-")
keep = "--serve" in sys.argv
PORT = 17791 if keep else 17790
bad = []

def ok(name, cond, info=""):
    print(("通过  " if cond else "失败  ") + name + ("" if cond else f"  {info}"))
    if not cond: bad.append(name)

app = os.path.join(T, "No Man's Sky.app/Contents/MacOS")
inst = os.path.join(T, "inst")
os.makedirs(app); os.makedirs(inst + "/build"); os.makedirs(T + "/saves/st_1/cache"); os.makedirs(T + "/saves/cache")
open(T + "/saves/st_1/save.hg", "w").write("存档内容")
# 游戏资源包：一个自己造的，其余在本机装有游戏时接到真的上面，只读
BANKS = "Contents/Resources/GAMEDATA/MACOSBANKS"
REAL = next((p for p in [os.path.expanduser(f"~/Library/Application Support/Steam/steamapps/common/No Man's Sky/No Man's Sky.app/{BANKS}")] if os.path.isdir(p)), None)
banks = os.path.join(T, "No Man's Sky.app", BANKS); os.makedirs(banks)
def lz4(b):
    """小压缩器：见过的四个字节就引用前面的，照 LZ4 的格式写；末尾十二个字节照抄"""
    def more(n): return b"" if n < 15 else b"\xff" * ((n - 15) // 255) + bytes([(n - 15) % 255])
    out, seen, i, done = b"", {}, 0, 0
    while i < len(b) - 12:
        k = b[i:i + 4]; j = seen.get(k, -1); seen[k] = i
        if j < 0 or i - j > 65535: i += 1; continue
        n = 4
        while i + n < len(b) - 5 and b[j + n] == b[i + n]: n += 1
        out += bytes([min(i - done, 15) << 4 | min(n - 4, 15)]) + more(i - done) + b[done:i] + struct.pack("<H", i - j) + more(n - 4); i += n; done = i
    return out + bytes([min(len(b) - done, 15) << 4]) + more(len(b) - done) + b[done:]
def pak(path, files, spoil=()):
    names = "\r\n".join(files).encode(); parts = [names, *files.values()]; body = b""; index = b""; base = 0x30 + 32 * len(parts)
    for d in parts: index += bytes(16) + struct.pack("<QQ", base + len(body), len(d)); body += d + bytes(-len(d) % 16)
    chunks = [body[i:i + 65536].ljust(65536, b"\0") for i in range(0, len(body), 65536)]; pressed = [c if i % 3 == 2 else lz4(c) for i, c in enumerate(chunks)]   # 每三块留一块不压，真包里压不小的块就是原样存的
    for i in spoil: pressed[i] = b"\xff" * 40
    data = base + 8 * len(chunks)
    with open(path, "wb") as f:
        f.write(b"HGPAK\0\0\0" + struct.pack("<5Q", 2, len(parts), len(chunks), 1, data) + index + b"".join(struct.pack("<Q", len(c)) for c in pressed))
        for c in pressed: f.write(c + bytes(-len(c) % 16))
noise = bytes((i * i >> 5) & 255 for i in range(200000))
PACKED = {"test/small.mbin": b"abc", "test/long.dds": noise, "test/same.bin": b"\x05" * 150000, "test/empty.mbin": b"", "test/tail.mbin": noise[:777]}
size = sum(len(d) + -len(d) % 16 for d in PACKED.values()) + 64
pak(banks + "/NMSARC.MetadataEtc.pak", {**{k.upper().replace("/", "\\") if "small" in k else k: v for k, v in PACKED.items()}, "test/pad.bin": bytes(131072), "test/bad.mbin": noise[:65536 * 2]}, spoil=[(size + 131072) // 65536 + 1])
for f in os.listdir(REAL) if REAL else []:
    if f != "NMSARC.MetadataEtc.pak": os.symlink(os.path.join(REAL, f), os.path.join(banks, f))
exe = os.path.join(app, "No Man's Sky")
subprocess.run(["clang", "-arch", "arm64", "-dynamiclib", "-install_name", "@loader_path/libsteam_api.dylib", "-o", app + "/libsteam_api.dylib", R + "/test/mock_steam.c"], check=True)
subprocess.run(["clang++", "-std=c++17", "-O1", "-arch", "arm64", "-Wl,-export_dynamic", "-o", exe, R + "/test/mock_game.cpp", app + "/libsteam_api.dylib"], check=True)
# 与真实游戏一样打开强化运行时保护，权限也相同，保证接入办法在这种保护下行得通
open(T + "/rights", "w").write('<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>com.apple.security.cs.allow-dyld-environment-variables</key><true/><key>com.apple.security.cs.disable-library-validation</key><true/></dict></plist>')
subprocess.run(["codesign", "-f", "-s", "-", "-o", "runtime", "--entitlements", T + "/rights", exe], check=True, capture_output=True)
shutil.copy(R + "/launch", inst); shutil.copy(R + "/build/nmslive.dylib", inst + "/build"); shutil.copy(R + "/build/nmsgpu", inst + "/build"); shutil.copytree(R + "/web", inst + "/web")
KEEP = 1200   # 模拟时把“早先取走的留多少艘”调小，好试丢弃
env = {"NMS_LIVE_KEEP": str(KEEP), "HOME": T, "PATH": "/usr/bin:/bin", "NMS_LIVE_MOCK": "1", "NMS_LIVE_PORT": str(PORT), "NMS_LIVE_SAVES": T + "/saves", "NMS_LIVE_LOG": T + "/log", "NMS_LIVE_TEXT_AUTO": "晨星号·二型"}
log = lambda: open(T + "/log").read()

def http(path, method="GET", headers=None):
    q = urllib.request.Request(f"http://127.0.0.1:{PORT}{path}", method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(q, timeout=8) as r: return r.status, r.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as e: return e.code, e.read().decode()

def post(op, choice, sub, x, y, **k):
    return json.loads(http(f"/api/{op}?" + urllib.parse.urlencode(dict(choice=choice, sub=sub, x=x, y=y, **k)), "POST", {"X-NMS-Live": "1"})[1])

def item(choice, sub, x, y):
    for g in json.loads(http("/api/state")[1])["groups"]:
        for s in g["stores"]:
            if (s["choice"], s["sub"]) == (choice, sub):
                return next((i for i in s["items"] if (i["x"], i["y"]) == (x, y)), None)

# 启动程序：兜底与参数
r = subprocess.run([inst + "/launch", exe, "exit", "带 空格"], env={**env, "STEAM_DYLD_INSERT_LIBRARIES": inst + "/build/nmslive.dylib"}, capture_output=True, text=True)
ok("参数原样传给游戏", "参数[1]=exit\n参数[2]=带 空格" in r.stdout, r)
ok("保留 Steam 自带的附加库", r.stdout.count("nmslive.dylib") == 2, r.stdout)
r = subprocess.run([inst + "/launch", os.path.join(T, "No Man's Sky.app"), "exit"], env={**env, "NMS_LIVE_OFF": "1"}, capture_output=True, text=True)
ok("给应用路径也能启动，可停用模块", r.returncode == 0 and "附加库=\n" in r.stdout, r)
os.rename(inst + "/build", inst + "/b2")
r = subprocess.run([inst + "/launch", exe, "exit"], env=env, capture_output=True, text=True)
ok("模块缺失时照常启动", r.returncode == 0 and "附加库=\n" in r.stdout, r)
os.rename(inst + "/b2", inst + "/build")
b = os.listdir(inst + "/backups")
ok("启动前备份存档", len(b) == 1 and open(f"{inst}/backups/{b[0]}/st_1/save.hg").read() == "存档内容", b)
ok("只备份存档目录", os.listdir(f"{inst}/backups/{b[0]}") == ["st_1"])
time.sleep(1.1)  # 备份目录按秒命名，等到下一秒
os.makedirs(inst + "/backups/我的备份"); [os.makedirs(f"{inst}/backups/20200101-0000{i:02d}") for i in range(25)]

p = subprocess.Popen([inst + "/launch", exe], env=env, stdout=subprocess.DEVNULL)
try:
    for _ in range(100):
        try: s = json.loads(http("/api/status")[1]); break
        except OSError: time.sleep(.05)
    else: raise SystemExit("网页服务没有启动\n" + log())
    left = os.listdir(inst + "/backups")
    ok("只保留最近 20 份备份，不碰其他目录", len(left) == 21 and "我的备份" in left, left)
    ok("接入每帧更新", s["ok"] and s["threadChanges"] == 0, s)
    ok("中文输入自检通过", s["textInput"], s)
    time.sleep(.5); s2 = json.loads(http("/api/status")[1])
    ok("忽略非每帧更新的调用", 0 < s2["frames"] - s["frames"] < 60, (s, s2))
    # 真游戏的内存池只有 4096 个线程座位（模拟游戏给 64 个），连续请求再多也不能把它坐满；几个连上不说话的也不能堵住别人
    idle = [socket.create_connection(("127.0.0.1", PORT)) for _ in range(6)]
    t = time.time(); http("/api/status"); quick = time.time() - t
    with concurrent.futures.ThreadPoolExecutor(6) as pool: many = list(pool.map(lambda _: http("/api/status")[0], range(5000)))
    ok("连续 5000 次请求不占满游戏的线程座位", many.count(200) == 5000 and p.poll() is None and quick < 1, (many.count(200), quick))
    for c in idle: c.close()
    st = json.loads(http("/api/state")[1])
    G = {g["key"]: g for g in st["groups"]}
    ok("栏目及顺序与游戏标签一致", list(G) == ["suit", "ship0", "ship1", "tool0", "tool1", "tool2", "vehicle", "freighter"], list(G))
    ok("认出手上的多用途工具和名称", [G[f"tool{i}"]["current"] for i in range(3)] == [False, True, False] and G["tool2"]["name"] == "工具2")
    ok("手上的多用途工具读最新数据，其余读收藏列表", item(3, 1, 0, 0)["amount"] == 90 and item(3, 0, 0, 0)["amount"] == 11)
    ok("载具显示当前召唤的那辆", G["vehicle"]["name"] == "巨像" and [(s["choice"], s["sub"], s["tech"]) for s in G["vehicle"]["stores"]] == [(10, 2, False), (11, 2, True)], G["vehicle"])
    ok("货船列出已建的贮藏箱和名称", [(s["choice"], s["name"]) for s in G["freighter"]["stores"]] == [(7, "主栏位"), (9, "货舱"), (8, "科技"), (12, "贮藏箱 0"), (15, '矿石"仓')], G["freighter"])
    ok("认出当前飞船和特殊船名", [g["current"] for g in st["groups"][1:3]] == [False, True] and st["groups"][2]["name"] == '晨"星')
    ok("格子解锁状态", sum(st["groups"][0]["stores"][0]["slots"]) == 24)

    ok("不列出没有格子的栏位", [s["choice"] for s in st["groups"][1]["stores"]] == [4, 5])

    ok("手上的多用途工具可装科技", post("set", 3, 1, 1, 0, id="BOLT")["ok"] and item(3, 1, 1, 0)["amount"] == 100 and item(3, 0, 1, 0) is None)
    ok("收着的多用途工具可装、改、移除科技", post("set", 3, 2, 1, 0, id="BOLT")["ok"] and post("set", 3, 2, 1, 0, id="BOLT", amount=7)["amount"] == 7 and item(3, 2, 1, 0)["amount"] == 7
       and item(3, 1, 1, 0)["amount"] == 100 and post("remove", 3, 2, 1, 0)["ok"] and item(3, 2, 1, 0) is None)
    ok("贮藏箱可改可放", post("set", 15, -1, 1, 0, id="LAND1", amount=500)["amount"] == 500 and post("set", 12, -1, 0, 0, id="CASING", amount=2)["ok"] and item(12, -1, 0, 0)["id"] == "CASING")
    ok("载具可放物品和科技", post("set", 10, 2, 1, 0, id="OXYGEN", amount=9)["ok"] and post("set", 11, 2, 0, 0, id="VEHICLE_GUN")["amount"] == 100)
    ok("改数量", post("set", 0, -1, 0, 0, id="FUEL1", amount=1234)["ok"] and item(0, -1, 0, 0)["amount"] == 1234)
    ok("超出上限按上限", post("set", 0, -1, 0, 0, id="FUEL1", amount=99999999)["amount"] == 9999)
    ok("新增原料", post("set", 0, -1, 5, 1, id="OXYGEN", amount=500, seen="")["ok"] and item(0, -1, 5, 1)["type"] == 0)
    ok("新增产品按上限", post("set", 7, -1, 1, 0, id="CASING", amount=50)["amount"] == 10 and item(7, -1, 1, 0)["type"] == 2)
    ok("替换物品", post("set", 4, 0, 0, 0, id="ANTIMATTER", amount=4, seen="LAND1")["ok"] and item(4, 0, 0, 0)["id"] == "ANTIMATTER")
    ok("各飞船互不影响", item(4, 1, 2, 1)["amount"] == 5 and item(4, 1, 0, 0) is None)
    ok("安装科技并充满", post("set", 5, 1, 2, 0, id="LAUNCHER")["amount"] == 200 and item(5, 1, 2, 0)["installed"])
    ok("科技充能可改", post("set", 1, -1, 0, 0, id="PROTECT", amount=100)["amount"] == 100)
    ok("移除物品", post("remove", 0, -1, 1, 0, seen="CASING")["ok"] and item(0, -1, 1, 0) is None)
    for name, r in {
        "拒绝未解锁格子": post("set", 0, -1, 9, 2, id="FUEL1", amount=1), "拒绝越界格子": post("set", 0, -1, 64, 0, id="FUEL1", amount=1),
        "拒绝负坐标": post("set", 0, -1, -1, 0, id="FUEL1", amount=1), "拒绝不存在的物品": post("set", 0, -1, 7, 0, id="NOPE", amount=1),
        "拒绝过长编号": post("set", 0, -1, 7, 0, id="A" * 40, amount=1), "拒绝科技装错位置": post("set", 1, -1, 5, 0, id="LAUNCHER"),
        "拒绝在科技栏放原料": post("set", 1, -1, 5, 0, id="FUEL1", amount=1), "拒绝零数量": post("set", 0, -1, 0, 0, id="FUEL1", amount=0),
        "拒绝非数字": post("set", 0, -1, 0, 0, id="FUEL1", amount="1x"), "拒绝无充能科技改数量": post("set", 1, -1, 1, 0, id="SCAN1", amount=5),
        "拒绝没有飞船的位置": post("set", 4, 7, 0, 0, id="FUEL1", amount=1), "拒绝范围外栏位": post("set", 22, -1, 0, 0, id="FUEL1", amount=1),
        "拒绝没建的贮藏箱": post("set", 13, -1, 0, 0, id="FUEL1", amount=1), "拒绝不存在的多用途工具": post("set", 3, 3, 0, 0, id="LASER"),
        "拒绝没召唤的载具": post("set", 10, 1, 0, 0, id="FUEL1", amount=1), "拒绝多用途工具放原料": post("set", 3, 1, 5, 0, id="FUEL1", amount=1),
        "拒绝多用途工具装飞船科技": post("set", 3, 0, 5, 0, id="LAUNCHER"), "拒绝贮藏箱装科技": post("set", 12, -1, 5, 0, id="LASER"),
        "拒绝已变化的格子": post("set", 0, -1, 0, 0, id="OXYGEN", amount=1, seen="LAND1"), "拒绝移除空格子": post("remove", 0, -1, 8, 0)}.items():
        ok(name, not r["ok"] and r["error"], r)
    r = post("set", 4, 1, 2, 1, id="REJECT", amount=1)
    ok("放入失败时恢复原物品", not r["ok"] and "已恢复" in r["error"] and item(4, 1, 2, 1)["amount"] == 5, r)
    # 检索判定
    ids = [i[0] for i in json.loads(http("/items.json")[1])]
    def fit(choice, sub): r = json.loads(http(f"/api/fits?choice={choice}&sub={sub}")[1]); return dict(zip(ids, r["fits"])) if r["ok"] and len(r["fits"]) == len(ids) else r
    main, gun, suit, car = fit(0, -1), fit(3, 1), fit(1, -1), fit(11, 2)
    ok("未安装的升级模块和扩展道具算物品", all(main[i] == "1" and gun[i] == k for i, k in (("U_LASER1", "M"), ("WEAP_INV_TOKEN", "P"))))
    ok("载具科技只能装载具科技栏", car["TRUCK_BODY02"] == "1" and main["TRUCK_BODY02"] == "T" and gun["TRUCK_BODY02"] == "T")
    ok("多用途工具科技不混入背包科技栏", gun["BOLT"] == "1" and suit["BOLT"] == "T" and suit["PROTECT"] == "1" and main["FUEL1"] == "1")
    ok("游戏里没有的编号不给选", main["TRA_ALLOY1"] == "0")
    ok("编号同时是物品和科技时按栏位区分", car["SUBFUEL"] == "1" and main["SUBFUEL"] == "1" and post("set", 11, 2, 2, 0, id="SUBFUEL")["ok"] and item(11, 2, 2, 0)["type"] == 1
       and post("set", 10, 2, 2, 0, id="SUBFUEL", amount=3)["ok"] and item(10, 2, 2, 0)["type"] == 2)
    ok("升级模块能放进主栏位", post("set", 0, -1, 8, 1, id="U_LASER1", amount=1)["ok"] and item(0, -1, 8, 1)["type"] == 2)
    r = post("set", 3, 1, 5, 0, id="WEAP_INV_TOKEN", amount=1); ok("科技栏放物品时说明原因", "是物品" in r.get("error", ""), r)
    # 增压
    def tune(op, choice, sub, **k): return json.loads(http(f"/api/{op}?" + urllib.parse.urlencode(dict(choice=choice, sub=sub, **k)), "POST", {"X-NMS-Live": "1"})[1])
    def store(choice, sub): return next(s for g in json.loads(http("/api/state")[1])["groups"] for s in g["stores"] if (s["choice"], s["sub"]) == (choice, sub))
    hot = lambda c, n: sorted((v[0], v[1]) for v in store(c, n)["special"] if v[2] == 4)
    before = store(3, 1)["items"]
    ok("有科技的格子也能设增压，科技不变", tune("boost", 3, 1, x=0, y=0, on=1)["count"] == 1 and hot(3, 1) == [(0, 0)] and store(3, 1)["items"] == before)
    ok("重复设增压不会多记", tune("boost", 3, 1, x=0, y=0, on=1)["count"] == 1 and len(store(3, 1)["special"]) == 1)
    ok("全部设为增压", tune("boost", 3, 1, all=1, on=1)["count"] == 24 and len(hot(3, 1)) == 24 and store(3, 1)["items"] == before)
    ok("取消指定格子的增压", tune("boost", 3, 1, x=0, y=0, on=0)["count"] == 23 and (0, 0) not in hot(3, 1))
    ok("全部取消增压", tune("boost", 3, 1, all=1, on=0)["count"] == 0 and store(3, 1)["special"] == [])
    ok("增压不影响别的多用途工具", hot(3, 0) == hot(3, 2) == [])
    r = tune("boost", 5, 0, all=1, on=1); ok("整栏增压跳过损坏的格子并保留损坏标记", r["count"] == 23 and r["skipped"] == 1 and [4, 0, 0] in store(5, 0)["special"], r)
    ok("整栏取消增压保留损坏标记", tune("boost", 5, 0, all=1, on=0)["ok"] and store(5, 0)["special"] == [[4, 0, 0]])
    # 扩格
    ok("上限按栏位和飞船种类取", [store(c, n)["limit"] for c, n in ((0, -1), (1, -1), (3, 1), (4, 0), (7, -1), (10, 2), (12, -1))] == [120, 60, 28, 33, 45, 0, 0])
    before = store(3, 1)["items"]
    r = tune("expand", 3, 1, count=1); s3 = store(3, 1); ok("加开一格", r["count"] == 25 and sum(s3["slots"]) == 25 and s3["items"] == before, r)
    ok("全部开满不超过上限", tune("expand", 3, 1, all=1)["count"] == 28 and sum(store(3, 1)["slots"]) == 28 and store(3, 1)["limit"] == 28)
    ok("开满后不能再加", "上限" in tune("expand", 3, 1, count=1)["error"])
    ok("收着的多用途工具可单独扩格", tune("expand", 3, 2, count=999)["count"] == 28 and sum(store(3, 0)["slots"]) == 24)
    ok("主栏位、飞船和货船可开满", [tune("expand", c, n, all=1)["count"] for c, n in ((0, -1), (1, -1), (4, 0), (5, 0), (7, -1))] == [120, 60, 33, 33, 45])
    ok("新开的格子能放物品", post("set", 0, -1, 9, 11, id="FUEL1", amount=5)["ok"] and item(0, -1, 9, 11)["amount"] == 5)
    for name, r in {"拒绝在主栏位设增压": tune("boost", 0, -1, x=0, y=0, on=1), "拒绝给损坏的格子设增压": tune("boost", 5, 0, x=4, y=0, on=1),
        "拒绝给未解锁格子设增压": tune("boost", 8, -1, x=9, y=2, on=1), "拒绝错误的增压参数": tune("boost", 1, -1, x=0, y=0, on=2), "拒绝缺少坐标": tune("boost", 1, -1, on=1),
        "拒绝扩展载具": tune("expand", 10, 2, all=1), "拒绝扩展贮藏箱": tune("expand", 12, -1, all=1), "拒绝收回格子": tune("expand", 8, -1, count=-3),
        "拒绝不写格数": tune("expand", 8, -1), "拒绝扩展没有的货舱": tune("expand", 6, 0, all=1), "拒绝扩展没有的飞船": tune("expand", 4, 5, all=1)}.items():
        ok(name, not r["ok"] and r["error"], r)
    ok("没有面板标记不能扩格", http("/api/expand?choice=0&sub=-1&all=1", "POST")[0] == 403)
    # 升级模块：游戏算作物品，装上后变成属性随机的科技
    ok("模块只能装进对应的科技栏", [fit(*k)["U_LASER1"] for k in ((3, 1), (5, 1), (1, -1), (0, -1))] == ["M", "P", "P", "1"] and fit(3, 1)["CASING"] == "P")
    spots = [(x, y) for y in range(store(3, 1)["h"]) for x in range(store(3, 1)["w"]) if store(3, 1)["slots"][y * store(3, 1)["w"] + x] and not item(3, 1, x, y)][:2]
    rs = [post("set", 3, 1, x, y, id="U_LASER1") for x, y in spots]; got = [item(3, 1, x, y) for x, y in spots]
    ok("直接装升级模块，两个属性不同", all(r["ok"] for r in rs) and all(g["id"].startswith("UP_LASER1#") and g["type"] == 1 and g["installed"] and not g["damage"] for g in got) and got[0]["id"] != got[1]["id"], (rs, got))
    ok("模块装不进别的科技栏", not post("set", 5, 1, 9, 0, id="U_LASER1")["ok"])
    # 选哪种属性最高：同一道算法在这里独立再算一遍，核对挑出来的确实是最高
    def rolls(x, y, id="U_LASER1", choice=3, sub=1): return json.loads(http(f"/api/rolls?choice={choice}&sub={sub}&x={x}&y={y}&id={id}")[1])
    o = rolls(*spots[0])["options"]
    ok("每种属性一个选项，选中的排最前且达到最高", [i["stats"][0][0] for i in o] == ["伤害", "散热", "范围"] and all(i["stats"][0][1] == i["stats"][0][2] for i in o), o)
    ok("其余属性也尽量齐全", all(len(i["stats"]) == 3 for i in o), o)
    ok("三种属性的最高值正确", [i["stats"][0][1] for i in o] == ["+30", "+10%", "-10%"], o)
    r = post("set", 3, 1, *spots[0], id="U_LASER1", seen=got[0]["id"], roll=o[0]["roll"]); ok("按选项装上指定的模块", r["ok"] and item(3, 1, *spots[0])["id"] == o[0]["roll"], r)
    o2 = rolls(*spots[1])["options"]; ok("同一栏已有相同的就换下一个，选中的属性仍是最高", o2[0]["roll"] != o[0]["roll"] and o2[0]["stats"][0][1] == "+30", o2)
    ok("原位重选仍给同一个", rolls(*spots[0])["options"][0]["roll"] == o[0]["roll"])
    for name, r in {"拒绝没列出的编号": post("set", 3, 1, *spots[1], id="U_LASER1", roll="UP_LASER1#00000"), "拒绝重复的模块": post("set", 3, 1, *spots[1], id="U_LASER1", roll=o[0]["roll"]),
        "拒绝给普通科技指定属性": post("set", 3, 1, *spots[1], id="BOLT", roll=o[0]["roll"]), "拒绝查询装不了的模块": rolls(9, 0, choice=5)}.items(): ok(name, not r["ok"] and r["error"], r)
    r = rolls(*spots[0], id="U_ODD1"); ok("算法对不上时不提供选择", r == {"ok": True, "options": []} and "与游戏不一致" in log(), r)
    ok("不提供选择时仍可随机安装", post("set", 3, 1, *spots[0], id="U_ODD1")["ok"] and item(3, 1, *spots[0])["id"].startswith("UP_ODD1#"))
    for x, y in spots: post("remove", 3, 1, x, y)
    # 充能与修复
    ok("区分要不要充能", item(1, -1, 0, 0)["charge"] and not item(1, -1, 2, 0)["charge"] and item(1, -1, 2, 0)["max"] == 100 and not item(0, -1, 0, 0)["charge"])
    r = post("set", 1, -1, 2, 0, id="JET1", amount=100); ok("不用充能的科技不能加满", "不需要充能" in r.get("error", "") and item(1, -1, 2, 0)["amount"] == 1, r)
    before = item(5, 1, 5, 0); r = tune("repair", 5, 1, x=5, y=0); now = item(5, 1, 5, 0)
    ok("修好当前飞船的一个科技，充能不变", r["count"] == 1 and before["damage"] == 1 and now == {**before, "damage": 0} and item(5, 1, 7, 0)["damage"] == 1, r)
    ok("修好其他飞船的科技", tune("repair", 5, 0, x=6, y=0)["count"] == 1 and item(5, 0, 6, 0)["damage"] == 0)
    ok("修好损坏的空格子", tune("repair", 5, 0, x=4, y=0)["count"] == 1 and [4, 0, 0] not in store(5, 0)["special"])
    ok("整栏修复：清走占位零件，保留增压", tune("repair", 4, 1, all=1)["count"] == 2 and store(4, 1)["special"] == [[6, 0, 4]] and item(4, 1, 6, 0) is None and item(4, 1, 2, 1))
    ok("清走其他飞船的占位零件", tune("repair", 4, 0, all=1)["count"] == 1 and store(4, 0)["special"] == [] and item(4, 0, 8, 0) is None)
    ok("没有损坏时说明", "没有损坏" in tune("repair", 5, 0, x=6, y=0)["error"] and "没有需要修复" in tune("repair", 5, 0, all=1)["error"] and not tune("repair", 5, 0, x=99, y=0)["ok"])
    # 从装备上拆下来、打包成物品的科技：编号里有二进制
    pk = [item(15, -1, x, 0) for x in (5, 6, 7)]
    ok("打包的科技给出可读编号和原来的科技", [(i["id"], i["pack"]) for i in pk] == [("^808401f23bd8#00000", "LASER"), ("^808002f222d8#00042", "UP_LASER1#00042"), ("^808003f23bd8#00000", "")] and "pack" not in item(15, -1, 1, 0), pk)
    ok("状态是合法文字，没有乱码", "\ufffd" not in http("/api/state")[1])
    ok("编号对不上时不动打包的科技", "已经变了" in post("remove", 15, -1, 5, 0, seen=pk[1]["id"])["error"] and "已经变了" in post("lock", 15, -1, 5, 0, on=1, seen=pk[1]["id"])["error"])
    ok("打包的科技可以锁定、移除", post("lock", 15, -1, 6, 0, on=1, seen=pk[1]["id"])["ok"] and post("lock", 15, -1, 6, 0, on=0)["ok"] and post("remove", 15, -1, 6, 0, seen=pk[1]["id"])["ok"] and item(15, -1, 6, 0) is None)
    # 锁定数量
    def game(*lines):   # 让模拟游戏在同一帧里执行这些动作，等它做完并补满
        open(T + "/cmd.tmp", "w").write("".join(" ".join(map(str, (l + (0, -1, 0, 0, 0, "-")[len(l) - 1:]))) + "\n" for l in lines)); os.rename(T + "/cmd.tmp", T + "/cmd")
        for _ in range(500):
            if not os.path.exists(T + "/cmd"): break
            time.sleep(.01)
        else: raise SystemExit("模拟游戏没有执行动作")
        f = json.loads(http("/api/status")[1])["frames"]
        while json.loads(http("/api/status")[1])["frames"] < f + 2: time.sleep(.01)
    lock = lambda c, n, x, y, on=1, **k: post("lock", c, n, x, y, on=on, **k)
    has = lambda c, n, x, y: (lambda i: i and (i["id"], i["amount"], i["locked"]))(item(c, n, x, y))
    for x, id, n in ((0, "FUEL1", 30), (1, "CASING", 3), (2, "OXYGEN", 40), (3, "LAND1", 50), (4, "LAND1", 60)): post("remove", 0, -1, x, 5); post("set", 0, -1, x, 5, id=id, amount=n)
    r = lock(0, -1, 0, 5, seen="FUEL1"); ok("锁定后立刻补满", r == {"ok": True, "amount": 9999} and has(0, -1, 0, 5) == ("FUEL1", 9999, True) and has(0, -1, 4, 5) == ("LAND1", 60, False), r)
    lock(0, -1, 1, 5); game(("use", 0, -1, 0, 5, 500), ("use", 0, -1, 1, 5, 1), ("use", 0, -1, 4, 5, 10))
    ok("扣减后立刻补满，没锁定的不管", has(0, -1, 0, 5) == ("FUEL1", 9999, True) and has(0, -1, 1, 5) == ("CASING", 10, True) and has(0, -1, 4, 5) == ("LAND1", 50, False))
    before = item(0, -1, 0, 5); game(("use", 0, -1, 0, 5, 99999)); ok("一次用光也会放回同一格", item(0, -1, 0, 5) == before, item(0, -1, 0, 5))
    ok("锁定时不能改数量", "已锁定" in post("set", 0, -1, 0, 5, id="FUEL1", amount=5)["error"] and has(0, -1, 0, 5)[1] == 9999)
    ok("重复锁定不出错", lock(0, -1, 0, 5)["ok"] and lock(0, -1, 0, 5, 0)["ok"] and not lock(0, -1, 0, 5, 0)["ok"] and "FUEL1：在面板里解除，共补满 2 次" in log(), log()[-300:])
    game(("use", 0, -1, 0, 5, 9)); ok("解除后照常扣减", has(0, -1, 0, 5) == ("FUEL1", 9990, False))
    game(("swap", 0, -1, 1, 5, 4, "ANTIMATTER")); ok("格子换成别的物品时解除锁定，不覆盖", has(0, -1, 1, 5) == ("ANTIMATTER", 4, False))
    lock(0, -1, 2, 5); ok("在面板里移除物品会解除锁定", post("remove", 0, -1, 2, 5)["ok"] and (game(), item(0, -1, 2, 5))[1] is None)
    ok("飞船和贮藏箱也能锁定，互不影响", lock(4, 1, 2, 1)["amount"] == 9999 and lock(15, -1, 1, 0)["amount"] == 9999 and (game(("use", 4, 1, 2, 1, 7), ("use", 15, -1, 1, 0, 7)), 1)[1] and has(4, 1, 2, 1)[1:] == has(15, -1, 1, 0)[1:] == (9999, True))
    lock(0, -1, 3, 5); lock(0, -1, 4, 5); game(("state", 0, -1, 0, 0, 1), ("use", 0, -1, 3, 5, 100), ("use", 0, -1, 4, 5, 99999))
    ok("读档时不补", has(0, -1, 3, 5)[1] == 9899 and item(0, -1, 4, 5) is None and not lock(0, -1, 0, 5)["ok"])
    game(("state", 0, -1, 0, 0, 0)); ok("读档后还是原来那件就继续锁定，没有了就解除，不凭空放入", has(0, -1, 3, 5) == ("LAND1", 9999, True) and item(0, -1, 4, 5) is None)
    game(("state", 0, -1, 0, 0, 2), ("use", 0, -1, 3, 5, 5)); game(("state", 0, -1, 0, 0, 0))
    ok("回到选存档界面后全部解除", has(0, -1, 3, 5) == ("LAND1", 9994, False) and not has(4, 1, 2, 1)[2] and "解除全部" in log())
    for name, r in {"拒绝锁定空格子": lock(0, -1, 2, 5), "拒绝锁定背包科技栏": lock(1, -1, 0, 0), "拒绝锁定飞船科技栏": lock(5, 1, 5, 0), "拒绝锁定多用途工具": lock(3, 1, 0, 0), "拒绝锁定未解锁格子": lock(12, -1, 9, 2),
        "拒绝锁定越界格子": lock(0, -1, 99, 0), "拒绝锁定已变化的格子": lock(0, -1, 0, 5, seen="LAND1"), "拒绝错误的锁定参数": lock(0, -1, 0, 5, 2), "拒绝锁定没有的飞船": lock(4, 7, 0, 0)}.items(): ok(name, not r["ok"] and r["error"], r)
    ok("没有面板标记不能锁定", http("/api/lock?choice=0&sub=-1&x=0&y=5&on=1", "POST")[0] == 403 and not has(0, -1, 0, 5)[2])
    # 中文输入：命名框请 Steam 弹键盘，由模块代答，结果只交给正在等的那个输入组件
    game(("type", 0, -1, 0, 0, 1))
    for _ in range(100):
        if os.path.exists(T + "/typed") and open(T + "/typed").read().endswith("\n"): break
        time.sleep(.02)
    time.sleep(.2)
    typed = open(T + "/typed").read() if os.path.exists(T + "/typed") else ""
    ok("命名框收到中文，只交给正在等的组件", typed == "1:1:晨星号·二型\n", typed)
    ok("记下了输入过程", "已接管 Steam 文字输入" in log() and "确认输入，交给 1 个输入组件" in log(), log()[-600:])
    # 聊天框：打开时弹小窗，确认后把字逐个放进游戏的待处理字符列表，列表满了分几帧放
    game(("chat", 0, -1, 0, 0, 1))
    for _ in range(100):
        if "已全部交给游戏" in log(): break
        time.sleep(.02)
    time.sleep(.2)
    chat = open(T + "/chat").read() if os.path.exists(T + "/chat") else ""
    ok("聊天框收到中文", chat == "晨星号·二型", chat)
    ok("聊天框自检通过", json.loads(http("/api/status")[1])["chatInput"])
    game(("chat", 0, -1, 0, 0, 0))
    # 好友码：不弹小窗，用游戏自己的键盘；它和聊天框共用“键盘文字输入中”，也不能误弹聊天小窗
    chats = log().count("聊天框确认输入")
    game(("type", 0, -1, 0, 0, 3)); time.sleep(.3)
    ok("输好友码时不弹小窗", "输入好友码，不弹小窗" in log() and open(T + "/typed").read() == typed, log()[-400:])
    ok("输好友码时不误弹聊天小窗", log().count("聊天框确认输入") == chats, log()[-400:])
    game(("leave", 0, -1, 0, 0, 0)); time.sleep(.3)
    ok("退出好友码页面时也不误弹", log().count("聊天框确认输入") == chats, log()[-400:])
    game(("chat", 0, -1, 0, 0, 0)); time.sleep(.1); game(("chat", 0, -1, 0, 0, 1)); time.sleep(.5)
    ok("输过好友码后聊天框照常弹", log().count("聊天框确认输入") == chats + 1 and open(T + "/chat").read() == chat * 2, log()[-400:])
    game(("chat", 0, -1, 0, 0, 0)); game(("type", 0, -1, 0, 0, 1)); time.sleep(.5)
    ok("输过好友码后命名框照常弹", open(T + "/typed").read() == typed * 2, open(T + "/typed").read())
    # 货币
    cash = lambda **k: json.loads(http("/api/money?" + urllib.parse.urlencode(k), "POST", {"X-NMS-Live": "1"})[1])
    wallet = lambda: json.loads(http("/api/state")[1])["money"]
    ok("三种货币互不影响", wallet() == [0, 0, 0] and cash(kind=0, value=4294967295)["ok"] and cash(kind=1, value=3000000000)["ok"] and cash(kind=2, value=12)["ok"] and wallet() == [4294967295, 3000000000, 12], wallet())
    ok("货币可以改少、改成 0", cash(kind=0, value=5)["value"] == 5 and cash(kind=2, value=0)["ok"] and wallet() == [5, 3000000000, 0], wallet())
    for k in (dict(kind=3, value=1), dict(kind=-1, value=1), dict(value=1), dict(kind=0), dict(kind=0, value=""), dict(kind=0, value="-1"), dict(kind=0, value="1.5"), dict(kind=0, value="4294967296"), dict(kind=0, value="9" * 30)):
        ok(f"拒绝错误的货币参数 {k}", not cash(**k)["ok"] and wallet() == [5, 3000000000, 0])
    # 找热点：用同一套算式把整颗假行星逐格穷举一遍，核对模块只走附近格子时没有漏、没有多
    def spots(r=65536., ua=3):
        N, out = int(r * math.pi / 900 + .5), []
        for i in range(N + 1):
            t0 = i * math.pi / N; n = r * math.sin(t0) * 2 * math.pi / 900; c = int(n)
            for j in range(1, c + 1) if c else (0, 1):
                for k in range(2):
                    h = (i * 7919 + j * 104729 + k * 31 + ua) * 2654435761 & 0xFFFFFFFF; h ^= h >> 15
                    t = t0 + ((h & 255) / 255 - .5) * .9 * 900 / r; q = (j + ((h >> 8 & 255) / 255 - .5) * .9) * 2 * math.pi / n if n > 0 else 0
                    out.append((1 << (h >> 16) % 5, (h >> 20) % 4, (math.sin(t) * math.sin(q), math.cos(t), math.sin(t) * math.cos(q))))
        return out
    world = spots()
    def stand(lat, lon, planet=2):   # 站在给定经纬度，面朝北
        a, o = math.radians(lat), math.radians(lon)
        u = (math.cos(a) * math.sin(o), math.sin(a), math.cos(a) * math.cos(o)); n = (-math.sin(a) * math.sin(o), math.cos(a), -math.sin(a) * math.cos(o))
        open(T + "/here.new", "w").write(" ".join(map(str, (planet, *(65600 * v for v in u), *n)))); os.rename(T + "/here.new", T + "/here"); time.sleep(.1)
        return u, n
    hot = lambda q="": json.loads(http("/api/hotspots" + q)[1])
    for lat, lon, far in ((0, 0, 5000), (12, 359.9, 8000), (-35, 180, 20000), (89.9, 10, 6000), (-88, 200, 9000), (60, -90, 60000), (80, 5, 60000)):
        u, n = stand(lat, lon); r = hot(f"?range={far}")
        arc = lambda d: math.acos(max(-1, min(1, sum(a * b for a, b in zip(u, d))))) * 65536
        need = [w for w in world if arc(w[2]) < far - 20]; got = {(k, g, x // 8, y // 8, z // 8) for k, g, _, x, y, z in r["list"]}
        lost = [w for w in need if not any((w[0], w[1], (round(w[2][0] * 65536) + a) // 8, (round(w[2][1] * 65536) + b) // 8, (round(w[2][2] * 65536) + c) // 8) in got for a in (0, -4, 4) for b in (0, -4, 4) for c in (0, -4, 4))]
        ok(f"热点不漏不多：纬度 {lat} 经度 {lon} 范围 {far}", not lost and len(need) <= len(r["list"]) <= len([w for w in world if arc(w[2]) < far + 20]) and len(need) > 50, (len(need), len(r["list"]), lost[:3]))
    u, n = stand(0, 0); r = hot()
    ok("热点：行星编号、位置、种类", r["planet"] == "30BE0002804D0E" and abs(r["pos"][2] - 65600) < 1 and r["kinds"] == {"2": "EX_BLUE", "4": "CAVE1", "8": "SAND1", "16": "GAS1", "32": ""} and "list" not in r, r)
    ok("热点：面朝北时右手边是东", r["look"][1] > .99 and r["right"][0] > .99, r)
    ok("热点：范围有上限", len(hot("?range=99999999")["list"]) == len(hot("?range=60000")["list"]))
    # 按符文查别的星球：半径、产物、名字来自那颗星球，中心用给定坐标；附近没有行星时也能查
    stand(0, 0, -1)
    away = spots(98304., 2)
    for at, far in (("+12.50, -86.97", 9000), ("-89.5,10", 7000), ("0,0", 60000)):
        a, o = (math.radians(float(v)) for v in at.split(","))
        u = (math.cos(a) * math.sin(o), math.sin(a), math.cos(a) * math.cos(o))
        r = hot("?" + urllib.parse.urlencode(dict(planet="20ab02804D0E", at=at, range=far)))
        arc = lambda d: math.acos(max(-1, min(1, sum(x * y for x, y in zip(u, d))))) * 98304
        need = [w for w in away if arc(w[2]) < far - 30]; got = {(k, g, x // 16, y // 16, z // 16) for k, g, _, x, y, z in r["list"]}
        lost = [w for w in need if not any((w[0], w[1], (round(w[2][0] * 98304) + a) // 16, (round(w[2][1] * 98304) + b) // 16, (round(w[2][2] * 98304) + c) // 16) in got for a in (0, -8, 8) for b in (0, -8, 8) for c in (0, -8, 8))]
        ok(f"按符文查星球不漏不多：中心 {at} 范围 {far}", not lost and len(need) <= len(r["list"]) <= len([w for w in away if arc(w[2]) < far + 30]) and len(need) > 50, (len(need), len(r["list"]), lost[:3]))
        ok(f"按符文查星球的中心位置：{at}", all(abs(x * 98304 - y) < 1 for x, y in zip(u, r["pos"])), r["pos"])
    r = hot("?planet=20AB02804D0E")
    ok("按符文查星球：编号、名字、产物", (r["planet"], r["name"], r["radius"]) == ("20AB0002804D0E", "World 20AB0002804D0E/1", 98304) and r["kinds"] == {"2": "EX_YELLOW", "4": "CAVE1", "8": "ASTEROID1", "16": "GAS3", "32": "OXYGEN"} and "list" not in r, r)
    ok("第一个符文是 0 时按第 1 颗，星系 0 号按 1 号", hot("?planet=000002804D0E")["planet"] == "10010002804D0E")
    for q, why in (("20AB02804D0", "12 个"), ("20AB02804D0E1", "12 个"), ("20AB02804D0G", "不正确"), ("", "12 个"), ("50AB02804D0E", "只有 4 颗"), ("230002804D0E", "没有星系")):
        ok(f"拒绝错误的符文 {q or '空'}", why in hot("?planet=" + q).get("error", ""), hot("?planet=" + q))
    for at in ("91,0", "x", "nan,0", "0,361", "5"): ok(f"拒绝错误的中心坐标 {at}", "中心坐标" in hot("?planet=20AB02804D0E&at=" + at).get("error", ""))
    r = hot("?planet=20AB02804D0E&galaxy=9"); ok("按符文能查别的银河系的星球", (r.get("planet"), r.get("name")) == ("20AB0902804D0E", "World 20AB0902804D0E/1"), r)
    for g in ("256", "-1", "x"): ok(f"拒绝错误的银河系 {g}", "银河系" in hot("?planet=20AB02804D0E&galaxy=" + g).get("error", ""), hot("?planet=20AB02804D0E&galaxy=" + g))
    r = json.loads(http("/api/galaxies")[1]); ok("银河系名称和当前所在", r["here"] == 0 and len(r["list"]) == 256 and r["list"][0] == ["欧几里得", "欧几里得"] and r["list"][255] == ["Galaxy255", "星河255"], str(r)[:200])
    # 找行星：模拟游戏里各项结果由编号打乱得出，这里用同一公式把起点附近全部算一遍，与模块找到的逐颗核对
    def mix(ua, salt): h = ((ua ^ (ua >> 32) * 31 ^ salt * 0x9E3779B9) & 0xFFFFFFFF) * 2654435761 & 0xFFFFFFFF; return h ^ h >> 15
    call = lambda q, m="POST": json.loads(http("/api/seek?" + urllib.parse.urlencode(q), m, {"X-NMS-Live": "1"})[1])
    def seek(q, enough=100, wait=20):
        r = call({"start": 1, **q}); end = time.time() + wait; got = r.get("list", [])
        while r["ok"] and r["on"] and len(got) < enough and time.time() < end: time.sleep(.03); r = call({"since": len(got), "id": r["id"]}, "GET"); got += r["list"]
        return r, got
    KEYS = ["star", "biome", "land", "size", "relief", "ring", "storm", "water", "guard", "rainbow", "filter", "sky", "sea", "grass", "leaf", "sand", "foam", "title"]
    def title(me, biome, sub):   # 遗迹星球的类型名：第 21 步随机数等概率抽一个
        return biome * 16 + (((mix(me, 51) * 0x5A76F899 + mix(me, 81)) & 0xFFFFFFFF) * [4, 3, 4, 3, 3, 4][biome] >> 32) if sub == 3 and biome < 6 else -1
    def truth(v, n):   # 某星区第 n 号星系的四颗行星，颜色除外
        star = 4 if n >= 0x3E9 else (n * 7 + (v & 0xFF)) % 4
        for i in range(1, 5):
            me = i << 52 | n << 40 | v
            biome = 14 if star == 4 and i == 1 else mix(me, 1) % 8
            yield me, [star, biome, biome * 32 + 1 + mix(me, 2) % 27, mix(me, 3) % 4, mix(me, 9) % 31, int(mix(me, 4) % 4 == 0), mix(me, 6) % 4, mix(me, 10) % 2, mix(me, 5) % 4, mix(me, 7) % 4, mix(me, 8) % 84]
    home = 0x02804D0E; count = lambda v: 0x200 if v >> 24 == 2 else 60
    here = [w for n in [*range(1, count(home) + 1), *range(0x3E9, 0x3EE)] for w in truth(home, n)]
    r, got = seek({}, 100)
    ok("找行星：不选条件时按编号全部列出，够 100 颗先停", r["full"] and not r["on"] and [(int(g[0], 16), g[3][:11]) for g in got] == here[:100] and r["from"] == "10BE02804D0E", (r["total"], got[:1], here[:1]))
    far = 9 << 32 | home; need = [w for n in [*range(1, count(home) + 1), *range(0x3E9, 0x3EE)] for w in truth(far, n) if w[1][1] == 3]
    r, two = seek({"from": "10BE02804D0E", "galaxy": 9, "biome": "3"}, len(need) + 1); mine = [(int(g[0], 16), g[3][:11]) for g in two if g[1] == 0]
    ok("找行星：能从别的银河系出发，不漏不多", need and mine == need[:100] and r["galaxy"] == 9 and all(g[0][4:6] == "09" for g in two), (len(need), len(mine), r))
    ok("找行星：不带银河系就是玩家所在的", call({"start": 1, "from": "10BE02804D0E"})["galaxy"] == 0); ok("找行星：拒绝错误的银河系", "银河系" in call({"start": 1, "from": "10BE02804D0E", "galaxy": 256}).get("error", ""))
    for q in ({"biome": "3", "storm": "0,1", "water": "1"}, {"size": "3", "ring": "1", "guard": "3"}, {"star": "2", "land": "5,6,7,37,38,39,69,70,71", "rainbow": "0"}, {"land": "20,53", "water": "1"}, {"star": "4", "land": ",".join(map(str, range(449, 463)))}, {"filter": "20,42,83"}, {"relief": "4,15,25", "water": "0"}, {"star": "0,4", "biome": "14"}, {"star": "4"}):
        want = {KEYS.index(k): set(map(int, v.split(","))) for k, v in q.items()}
        need = [w for w in here if all(w[1][k] in v for k, v in want.items())]
        r, got = seek({"from": "10BE02804D0E", **q}, len(need) + 1); mine = [(int(g[0], 16), g[3][:11]) for g in got if g[1] == 0]
        ok(f"找行星不漏不多：{q}", need and mine == need[:100] and all(g[3][k] in v for g in got for k, v in want.items()), (len(need), len(mine), r))
        ok("找行星：由近到远", [g[1] for g in got] == sorted(g[1] for g in got) and (len(got) >= 100 or got[-1][1] > 0), got[-1:])
    ok("只找紫色时只算紫色星系", {g[3][0] for g in got} == {4} and r["systems"] * 4 == r["planets"] and all(0x3E9 <= int(g[0], 16) >> 40 & 0xFFF < 0x3EE for g in got), r)
    near = [g for g in got if g[1] == 400]; r = call({"more": 1, "id": r["id"], "since": len(got)})
    while r["on"] and len(near) < 120: time.sleep(.03); r = call({"id": r["id"], "since": len(got)}, "GET"); got += r["list"]; near = [g for g in got if g[1] == 400]
    def around(g): v = int(g[0], 16) & 0xFFFFFFFF; return v >> 24, v >> 12 & 0xFFF, v & 0xFFF
    ok("找行星：先看紧挨着的六个星区，接着找时不重复不遗漏", {around(g) for g in near} == {(1, 0x804, 0xD0E), (3, 0x804, 0xD0E), (2, 0x803, 0xD0E), (2, 0x805, 0xD0E), (2, 0x804, 0xD0D), (2, 0x804, 0xD0F)} and len({g[0] for g in got}) == len(got) and len(near) == 120, ({around(g) for g in near}, len(near)))
    old = [w for w in here if w[1][2] % 32 == 3 and w[1][1] < 6]; every = {title(w[0], w[1][1], 3) for w in old}
    r, got = seek({"land": "3,35,67,99,131,163"}, 100); mine = {int(g[0], 16): g[3][17] for g in got}
    ok("找行星：遗迹星球都算出类型名", got and all(v == title(m, *divmod(g[3][2], 32)) >= 0 for (m, v), g in zip(mine.items(), got)) and len({v for v in mine.values()}) > 12, list(mine.items())[:3])
    for q in ("3", "0,1,2", "18,33,82"):
        pick = set(map(int, q.split(","))); need = [w[0] for w in old if title(w[0], w[1][1], 3) in pick]
        r, got = seek({"title": q}, len(need) + 1); ok(f"找行星：按类型名筛不漏不多 {q}", need and [int(g[0], 16) for g in got if g[1] == 0] == need[:100] and all(g[3][17] in pick and g[3][2] % 32 == 3 for g in got) and "title" in r["fit"], (len(need), len(got), r))
    ok("找行星：不是遗迹的星球没有类型名", all(g[3][17] == -1 for g in seek({"land": "1,2,4"}, 20)[1]))
    r, got = seek({"star": "0", "sea": "0", "sky": "2,3,5,7"}, 30)
    ok("找行星：颜色按色系筛，没有水的不算有水色", got and all(g[3][12] == 0 and g[3][7] == 1 and g[4][1] == 0xCC0000 and g[3][11] in (2, 3, 5, 7) for g in got), got[:2])
    foam = lambda g: mix(int(g[0], 16), 13) % 4 if g[3][7] else 0
    r, wet = seek({"foam": "1,3"}, 30); ok("找行星：按发光浪花筛，没有水的不算", wet and all(g[3][7] == 1 and g[3][16] in (1, 3) and g[3][16] == foam(g) for g in wet) and all(g[3][16] == foam(g) for g in got), wet[:2])
    ok("找行星：带名字和产物", got[0][2].startswith("World ") and got[0][5] == ["EX_YELLOW", "CAVE1", "ASTEROID1", "GAS3", "OXYGEN"], got[0])
    r, got = seek({"enough": "1", "biome": "3", "storm": "0,1", "water": "1"}, 1); seen = [w[1] for w in here[:r["planets"]]]
    ok("找行星：找够自己选的颗数就停，并如实统计每个条件", r["full"] and not r["on"] and 1 <= len(got) <= 4 and r["sample"] == r["planets"] <= len(here) and r["fit"] == {"biome": sum(v[1] == 3 for v in seen), "storm": sum(v[6] < 2 for v in seen), "water": sum(v[7] for v in seen)}, (r, len(got)))
    r = call({"more": 1, "enough": "3"}); end = time.time() + 5
    while r["on"] and time.time() < end: time.sleep(.03); r = call({}, "GET")
    ok("找行星：接着找时可以改颗数", r["full"] and len(got) + 3 <= r["total"] <= len(got) + 6, r)
    r, got = seek({"water": "0", "sea": "0", "size": "1"}, 1, 1.5); ok("找行星：指出从不同时出现的条件", not got and r["clash"] == [["water", "sea"]] and r["sample"] > 300, r)
    r, got = seek({"star": "0,1,2,3", "biome": "14"}, 1, 1.5); ok("找行星：指出一颗都不符合的条件", not got and r["fit"]["biome"] == 0 and r["fit"]["star"] == r["sample"] > 300 and not r["clash"], r)
    for n in ("0", "1001", "x"): ok(f"找行星：拒绝颗数 {n}", "1 到 1000" in call({"start": 1, "enough": n}).get("error", ""))
    call({"start": 1, "biome": "9", "size": "4"})
    r = call({"stop": 1}); a = call({}, "GET"); time.sleep(.2); b = call({}, "GET"); ok("找行星：能停止", not r["on"] and a["systems"] == b["systems"], (a, b))
    r = call({"more": 1}); time.sleep(.2); b = call({}, "GET"); ok("找行星：停了能接着找", r["on"] and b["systems"] > a["systems"] and b["id"] == a["id"], b)
    def rate(): f = lambda: json.loads(http("/api/status")[1])["frames"]; a = f(); time.sleep(.5); return f() - a
    call({"start": 1, "star": "4", "biome": "9"}); a = rate(); on = call({}, "GET"); call({"stop": 1}); b = rate()
    ok("找行星时游戏照常走", on["on"] and on["systems"] > 100 and a >= b * .5, (a, b, on))
    r, got = seek({"from": "13E902804D0E", "star": "4"}, 5); ok("可以从紫色星系出发", r["ok"] and r["from"] == "13E902804D0E" and got, r)
    ok("按符文能查紫色星系的星球", hot("?planet=13E902804D0E").get("planet") == "13E90002804D0E", hot("?planet=13E902804D0E"))
    for q, why in (({"from": "10BE0280"}, "12 个"), ({"from": "130002804D0E"}, "没有星系"), ({"biome": "x"}, "筛选条件"), ({"biome": "1,200"}, "筛选条件"), ({"land": "3,544"}, "筛选条件")): ok(f"找行星：拒绝 {q}", why in call({"start": 1, **q}).get("error", ""), call({"start": 1, **q}))
    ok("没有面板标记不能开始找", http("/api/seek?start=1", "POST")[0] == 403)
    open(T + "/wrong", "w").close(); r, got = seek({}, 1, 3); os.remove(T + "/wrong")
    ok("游戏算法变了就停下并说明", not r["on"] and "对不上" in r["problem"] and not got, r)
    r, got = seek({"biome": "3"}, 5); ok("恢复后能重新找", got and not r["problem"], r)
    call({"stop": 1})
    # 找拦截机：外观种子照游戏的完整顺序逐个数出来，与模块跳着算的核对
    def dice(seed):
        lo, hi = seed & 0xFFFFFFFF, seed >> 32; w = max(1, lo); c = hi ^ lo ^ (lo >> 16 | lo << 16 & 0xFFFFFFFF)
        while True: t = w * 0x5A76F899 + c; w, c = t & 0xFFFFFFFF, t >> 32; yield w
    def look(system):
        r = dice(system); skip = 10 + (28 if (system >> 40 & 0xFFF) >= 0x3E9 else 180 + ((system & 0xFFFFFFFF) * 7 & 0xFFFFFFFF ^ system >> 40) % 1700) + 3 + 84
        for _ in range(skip): next(r)
        lo = next(r); hi = next(r); v = (hi << 32 | lo) ^ hi >> 1; q = (1 << 64) - 1
        v = v * 0x64DD81482CBD31D7 & q; v ^= v >> 33; v = v * 0xE36AA5C613612997 & q; return v ^ v >> 33
    wcall = lambda q, m="POST": json.loads(http("/api/wreck?" + urllib.parse.urlencode(q), m, {"X-NMS-Live": "1"})[1])
    def wreck(q, enough=100, wait=20):
        r = wcall({"start": 1, **q}); end = time.time() + wait; got = r.get("list", [])
        while r["ok"] and r["on"] and len(got) < enough and time.time() < end: time.sleep(.03); r = wcall({"since": len(got), "id": r["id"]}, "GET"); got += r["list"]
        return r, got
    stand(0, 0)
    # 腐化还不够：无人星系（种族 7）没有，死寂 0、怪异 4、水世界 6、气态巨行星 7 也没有
    bad_at = lambda n: 0 if mix(n << 40 | home, 13) % 8 == 7 else sum(1 << i - 1 for i in range(1, 5) if mix(i << 52 | n << 40 | home, 5) % 4 == 3 and mix(i << 52 | n << 40 | home, 12) % 8 in (1, 2, 3, 5))
    all_n = [*range(1, count(home) + 1), *range(0x3E9, 0x3EE)]; starof = lambda n: 4 if n >= 0x3E9 else (n * 7 + (home & 0xFF)) % 4
    for q in ({}, {"star": "0,2"}, {"star": "4"}):
        pick = set(map(int, q["star"].split(","))) if q else {0, 1, 2, 3, 4}
        need = [[f"{n << 40 | home:014X}", 0, f"{look(n << 40 | home):016X}", starof(n), bad_at(n)] for n in all_n if bad_at(n) and starof(n) in pick]
        r, got = wreck({"from": "10BE02804D0E", **q}, len(need) + 1); wcall({"stop": 1})
        ok(f"找拦截机：不漏不多，外观种子和有坠毁点的行星都对 {q or '不限'}", need and [g for g in got if g[1] == 0] == need and all(g[3] in pick for g in got), (len(need), len(got), r, got[:1], need[:1]))
    sky = 9 << 32 | home; bad_there = lambda n: 0 if mix(n << 40 | sky, 13) % 8 == 7 else sum(1 << i - 1 for i in range(1, 5) if mix(i << 52 | n << 40 | sky, 5) % 4 == 3 and mix(i << 52 | n << 40 | sky, 12) % 8 in (1, 2, 3, 5))
    need = [[f"{n << 40 | sky:014X}", 0, f"{look(n << 40 | sky):016X}", starof(n), bad_there(n)] for n in all_n if bad_there(n)]
    r, two = wreck({"from": "10BE02804D0E", "galaxy": 9}, len(need) + 1); wcall({"stop": 1})
    ok("找拦截机：能从别的银河系出发，不漏不多", need and [g for g in two if g[1] == 0] == need and r["galaxy"] == 9 and all(g[0][4:6] == "09" for g in two), (len(need), len(two), r.get("error"), two[:1], need[:1]))
    ok("找拦截机：拒绝错误的银河系", "银河系" in wcall({"start": 1, "from": "10BE02804D0E", "galaxy": 256}).get("error", "")); r, got = wreck({"from": "10BE02804D0E", "star": "4"}, len(got)); wcall({"stop": 1})
    ok("找拦截机：由近到远", [g[1] for g in got] == sorted(g[1] for g in got) and got[-1][1] > 0 and r["from"] == "10BE02804D0E", got[-1:])
    a = wcall({}, "GET"); time.sleep(.2); b = wcall({}, "GET"); ok("找拦截机：能停止", not b["on"] and a["systems"] == b["systems"], (a["systems"], b["systems"]))
    n = b["total"]; r = wcall({"more": 1, "id": b["id"], "since": n}); time.sleep(.3); c = wcall({"id": b["id"], "since": n}, "GET"); ok("找拦截机：停了能接着找，编号不变", r["on"] and c["id"] == b["id"] and c["total"] > n and not {g[0] for g in c["list"]} & {g[0] for g in got}, c["total"])
    c = wcall({"id": b["id"], "since": c["total"]}, "GET"); time.sleep(.5); a = wcall({"id": b["id"], "since": c["total"]}, "GET"); time.sleep(.3); d = wcall({"id": b["id"], "since": c["total"]}, "GET"); ok("找拦截机：面板没取走一千艘就先等，免得找过头", a["on"] and a["total"] == c["total"] + 1000 == d["total"], (c["total"], a["total"], d["total"]))
    # 不限数量：早就取走的从头丢，编号照旧；记住进度后能接着找，中间不漏
    wcall({"stop": 1}); e = wcall({"id": d["id"], "since": 0}, "GET"); ok("找拦截机：找多少都不停，只丢最早取走的", 0 < e["first"] and len(e["list"]) == 1000 and e["total"] - e["first"] >= 1000 and e["total"] > KEEP, (e["first"], e["total"]))
    r, one = wreck({"from": "10BE02804D0E"}, 600); wcall({"stop": 1}); r = wcall({"id": r["id"], "since": len(one)}, "GET"); one += r["list"]; ok("找拦截机：头一次不是接着找的", not r["resumed"] and len(one) == r["total"], (len(one), r["total"]))
    r2, two = wreck({"from": r["from"], "galaxy": r["galaxy"], "mark": r["mark"]}, 900); wcall({"stop": 1}); r3, whole = wreck({"from": "10BE02804D0E"}, len(one) + 700); wcall({"stop": 1}); a = {g[0] for g in one}; b = [g[0] for g in one] + [g[0] for g in two if g[0] not in a]; n = min(len(b), len(whole))
    ok("找拦截机：接着上次的进度找，不漏也不乱", r2["resumed"] and r2["systems"] > r["systems"] and n > len(one) + 300 and b[:n] == [g[0] for g in whole][:n], (len(one), len(two), len(whole), r["mark"]))
    for q in ({"mark": "x", "from": "10BE02804D0E"}, {"mark": "1,2,3"}, {"mark": "999,0,0", "from": "10BE02804D0E"}): ok(f"找拦截机：拒绝错误的进度 {q}", "进度" in wcall({"start": 1, **q}).get("error", ""))
    r, got = wreck({"from": "10BE02804D0E"}, 100); d = b = wcall({"id": r["id"], "since": len(got)}, "GET")
    call({"start": 1, "biome": "9", "size": "4"}); a = call({}, "GET"); c = d = wcall({"id": b["id"], "since": d["total"]}, "GET")
    for _ in range(50):   # 电脑忙时慢，等两边都有进展
        time.sleep(.1); b = call({}, "GET"); d = wcall({"id": c["id"], "since": d["total"]}, "GET")
        if b["systems"] > a["systems"] and d["systems"] > c["systems"]: break
    ok("找拦截机和找行星可以同时进行", b["on"] and d["on"] and b["systems"] > a["systems"] and d["systems"] > c["systems"], (a["systems"], b["systems"], c["systems"], d["systems"]))
    a = rate(); call({"stop": 1}); wcall({"stop": 1}); b = rate(); ok("两样一起找时游戏照常走", a >= b * .5, (a, b))
    for q, why in (({"star": "5"}, "恒星颜色"), ({"star": "x"}, "恒星颜色"), ({"from": "10BE0280"}, "12 个"), ({"from": "130002804D0E"}, "没有星系")): ok(f"找拦截机：拒绝 {q}", why in wcall({"start": 1, **q}).get("error", ""), wcall({"start": 1, **q}))
    # 快速搜索：先用公式算外观再让游戏核对。结果应当正好是逐个搜索到的里面合条件的那些，次序也一样
    rolls_of = lambda seed: (lambda r: (next(r) * 4 >> 32, next(r) * 16 >> 32))(dice(int(seed, 16)))
    RULE = "2.4.-1.0.-1.-1.16." + ".".join(["0", "0"] + ["-1"] * 14); fit = lambda g: rolls_of(g[2])[0] == 1 and rolls_of(g[2])[1] < 2
    r, slow = wreck({"from": "10BE02804D0E"}, 9000, 40); wcall({"stop": 1}); far = slow[-1][1]
    for star in ({}, {"star": "4"}, {"star": "1,2"}):
        want = [g for g in slow if g[1] < far and fit(g) and (not star or str(g[3]) in star["star"].split(","))]
        r, fast = wreck({"from": "10BE02804D0E", "quick": RULE, **star}, len(want) + 20, 40); wcall({"stop": 1}); got = [g for g in fast if g[1] < far]
        ok(f"快速搜索：不漏不多，次序和逐个搜索一样 {star or '不限'}", len(want) > (3 if star.get("star") == "4" else 10) and got == want and r["quick"] and r["zones"] > 0, (len(want), len(got), len(fast), r["systems"], r["zones"]))
    r, fast = wreck({"from": "10BE02804D0E", "quick": RULE}, 60, 40); wcall({"stop": 1}); a = wcall({"id": r["id"], "since": len(fast)}, "GET"); time.sleep(.3); b = wcall({"id": r["id"], "since": len(fast)}, "GET"); ok("快速搜索：能停止", not b["on"] and a["total"] == b["total"] and a["zones"] == b["zones"], (a["zones"], b["zones"]))
    fast += b["list"]; c = wcall({"more": 1, "id": r["id"], "since": len(fast)}); time.sleep(1.5); c = wcall({"id": r["id"], "since": len(fast)}, "GET"); wcall({"stop": 1}); ok("快速搜索：停了能接着找，不重复", c["on"] and len(c["list"]) > 5 and not {g[0] for g in c["list"]} & {g[0] for g in fast}, len(c["list"]))
    r2, two = wreck({"from": b["from"], "galaxy": b["galaxy"], "mark": b["mark"], "quick": RULE}, 30); wcall({"stop": 1}); a = {g[0] for g in fast}; seq = [g for g in two if g[0] not in a]; n = min(len(seq), len(c["list"]))
    ok("快速搜索：重启后能接着上次的进度，不漏", r2["resumed"] and r2["zones"] >= b["zones"] and n > 5 and seq[:n] == c["list"][:n], (len(seq), len(c["list"]), b["mark"]))
    r, got = wreck({"from": "10BE02804D0E", "star": "4", "quick": "1.2.-1.-1"}, 1, 2); a = rate(); wcall({"stop": 1}); b = rate(); ok("快速搜索：一艘都不合时不停地往外找，不拖慢游戏", not got and r["zones"] > 20000 and a >= b * .5, (r["zones"], a, b))
    ids = ".".join(map(str, range(64))); paint = f"100.{ids}." + ".".join(["0.0"] * 2 + ["f" * 16 + "." + "f" * 16] + ["0.0"]); coat = lambda g: (lambda r: [next(r) for _ in range(4)][3] * 4 >> 32)(dice(int(g[2], 16)))
    want = [g for g in slow if g[1] < far and fit(g) and coat(g) == 2]; r, fast = wreck({"from": "10BE02804D0E", "quick": RULE, "paint": paint}, len(want) + 5, 40); wcall({"stop": 1}); got = [g for g in fast if g[1] < far]; ok("快速搜索：颜色也能先筛，不漏不多", len(want) > 5 and got == want, (len(want), len(got)))
    # GPU 搜索：从起点那个星区的编号往后数，结果应当和逐个算的一样，不管远近
    if subprocess.run([R + "/build/nmsgpu", "0", "0", "0", "1", "0", "1", "1.2.-1.-1", "", "0"], stdin=subprocess.DEVNULL, capture_output=True, text=True).stdout.startswith("E "): print("跳过  GPU 搜索（这台电脑没有能用的显卡）")
    else:
        def ahead(ns, many, gal=0, most=60):
            out = []
            for i in range(many):
                v = gal << 32 | (home + i & 0xFFFFFFFF)
                for n in ns(v & 0xFFFFFFFF):
                    if mix(n << 40 | v, 13) % 8 == 7: continue
                    bad = sum(1 << j - 1 for j in range(1, 5) if mix(j << 52 | n << 40 | v, 5) % 4 == 3 and mix(j << 52 | n << 40 | v, 12) % 8 in (1, 2, 3, 5)); seed = f"{look(n << 40 | v):016X}"
                    if bad and fit([0, 0, seed]): out.append([f"{n << 40 | v:014X}", seed, bad])
                if len(out) >= most: break
            return out[:most]
        short = lambda l: [[g[0], g[2], g[4]] for g in l]; violet = lambda v: range(0x3E9, 0x3EE); C = {"from": "10BE02804D0E", "quick": RULE, "card": 1}
        want = ahead(violet, 6000); r, got = wreck({**C, "star": "4"}, 60); wcall({"stop": 1}); ok("GPU 搜索：紫色星系不漏不多", len(want) == 60 and short(got)[:60] == want and r["card"]["purple"] and r["quick"], (len(want), len(got), short(got)[:2], want[:2], r.get("error"), r.get("problem")))
        ok("GPU 搜索：离起点的距离对", all(abs(g[1] - 400 * abs((int(g[0][-3:], 16) ^ 0x800) - (home & 0xFFF ^ 0x800))) < 1 for g in got[:60] if int(g[0][6:11], 16) == home >> 12), got[:3])
        want = ahead(violet, 6000, 9); r, got = wreck({**C, "star": "4", "galaxy": 9, "card": "all"}, 60); wcall({"stop": 1}); ok("GPU 搜索：能从别的银河开始", short(got)[:60] == want and r["card"]["galaxy"] == 9 and r["card"]["steps"] == 256, (len(got), r.get("card")))
        want = [g for g in ahead(lambda v: range(1, count(v) + 1), 60, most=200) if (int(g[0][:4], 16) * 7 + int(g[0][-2:], 16)) % 4 in (1, 2)][:60]; r, got = wreck({**C, "star": "1,2"}, 200, 40); wcall({"stop": 1})
        ok("GPU 搜索：别的颜色也不漏不多，合条件的多到装不下时也对", len(want) > 20 and short(got)[:len(want)] == want and not r["card"]["purple"], (len(want), len(got), short(got)[:2], want[:2], r.get("card"), r.get("problem")))
        r, one = wreck({**C, "star": "4"}, 60); b = wcall({"stop": 1, "id": r["id"], "since": len(one)}); one += b["list"]; time.sleep(.3); d = wcall({"id": r["id"], "since": len(one)}, "GET"); ok("GPU 搜索：能停止", not d["on"] and d["mark"] == b["mark"] and d["total"] == b["total"], (b["mark"], d["mark"]))
        c = wcall({"more": 1, "id": r["id"], "since": len(one)}); time.sleep(.5); c = wcall({"id": r["id"], "since": len(one)}, "GET"); wcall({"stop": 1}); ok("GPU 搜索：停了能接着找，不重复", len(c["list"]) > 5 and not {g[0] for g in c["list"]} & {g[0] for g in one}, len(c["list"]))
        NONE = {"from": "10BE02804D0E", "quick": "1.2.-1.-1", "star": "4", "card": 1, "full": 1}; LONG = {**NONE, "star": "1"}; r, _ = wreck(LONG, 1, 1); b = wcall({"stop": 1}); at = b["mark"].split(","); r2, _ = wreck({**LONG, "mark": b["mark"]}, 1, .5); wcall({"stop": 1})
        ok("GPU 搜索：重启后能接着上次的进度", int(at[1]) > 0 and r2["resumed"] and int(r2["mark"].split(",")[1]) >= int(at[1]), (b["mark"], r2.get("mark"), r2.get("error")))
        a = rate(); r, _ = wreck(NONE, 1, 60); ok("GPU 搜索：一个银河扫完就结束", not r["on"] and r["end"] and r["card"]["part"] == 1 and r["zones"] == 1 << 32, r); ok("GPU 搜索：扫完以后不能接着找", "扫完" in wcall({"more": 1}).get("error", ""))
        running = lambda: subprocess.run(["pgrep", "-f", inst + "/build/nmsgpu"], capture_output=True, text=True).stdout.split()
        def soon(test):
            for _ in range(40):
                if test(): return True
                time.sleep(.05)
        r, _ = wreck({**LONG, "card": "all"}, 1, .5); ok("GPU 搜索：同时只开一个程序", len(running()) == 1, running()); subprocess.run(["kill", *running()]); ok("GPU 搜索：显卡程序没了会说明", soon(lambda: "GPU 搜索停了" in wcall({}, "GET")["problem"]) and not wcall({}, "GET")["on"], wcall({}, "GET")); c = wcall({"more": 1}); time.sleep(.4); d = wcall({}, "GET"); ok("GPU 搜索：没了以后能接着找", d["on"] and not d["problem"] and d["zones"] >= r["zones"], (r["zones"], d)); b = wcall({"full": 0}); ok("GPU 搜索：能随时改用几成", b["ok"] and b["on"], b)
        r, _ = wreck({"from": "10BE02804D0E", "quick": RULE}, 5); ok("GPU 搜索：改用快速搜索时显卡程序就退出", soon(lambda: not running()) and r["quick"] and "card" not in r, running()); wcall({"stop": 1})
        os.rename(inst + "/build/nmsgpu", inst + "/build/x"); ok("GPU 搜索：没有显卡程序时直接说明", "打不开" in wcall({"start": 1, **C}).get("error", "") and not wcall({}, "GET")["on"]); os.rename(inst + "/build/x", inst + "/build/nmsgpu")
        # 种子计算（GPU 加速）：和坐标搜索各用各的，互不打断
        def forge(q, method="POST"): return json.loads(http("/api/forge?" + urllib.parse.urlencode(q), method, {"X-NMS-Live": "1"})[1])
        r, _ = wreck(LONG, 1, .3); a = forge({"start": 1, "quick": RULE}); d = forge({"id": a["id"]}, "GET")
        for _ in range(60):
            if d["seeds"]: break
            time.sleep(.05); d = forge({"id": a["id"]}, "GET")
        ok("GPU 种子计算：给的种子都合条件", d["ok"] and d["on"] and d["tries"] > 0 and len(d["seeds"]) > 5 and all(fit([0, 0, s]) for s in d["seeds"]), d); ok("GPU 种子计算：不打断坐标搜索", wcall({}, "GET")["on"] and len(running()) == 2, running())
        e = forge({"id": a["id"], "since": d["next"]}, "GET"); ok("GPU 种子计算：接着取不重复", not set(e["seeds"]) & set(d["seeds"]))
        b = forge({"start": 1, "quick": RULE}); c = forge({"stop": 1, "id": a["id"]}); ok("GPU 种子计算：迟到的叫停不影响新的一次", b["id"] > a["id"] and c["on"]); c = forge({"stop": 1, "id": b["id"]}); ok("GPU 种子计算：能叫停，程序也退出", not c["on"] and soon(lambda: len(running()) == 1), running()); wcall({"stop": 1})
        node = shutil.which("node"); ASK = "1.8.-1.-1.-1.-1.-1.-1.-1.0"
        if node:   # 倒着算：格子由面板编好带过来
            grid = subprocess.run([node, "--input-type=module", "-e", f"import {{ forger }} from '{R}/web/nms.js'; console.log(forger('{ASK}', '').grid())"], capture_output=True, text=True).stdout.strip()
            a = forge({"start": 1, "quick": ASK, "grid": grid}); got = soon(lambda: forge({"id": a["id"]}, "GET")["seeds"]); d = forge({"id": a["id"]}, "GET"); forge({"stop": 1, "id": a["id"]})
            ok("GPU 种子计算：带着格子就倒着算", a["ok"] and a["aimed"] and got and not d["problem"], (len(grid), a, d["problem"])); ok("GPU 种子计算：不带格子时说明是随便试", b["aimed"] is False)
        ok("GPU 种子计算：拒绝读不懂的格子", "读不懂" in forge({"start": 1, "quick": ASK, "grid": "x;1"}).get("error", "")); a = forge({"start": 1, "quick": ASK, "grid": "1,2,3"}); ok("GPU 种子计算：格子残缺时停下并说明", soon(lambda: "读不懂" in forge({"id": a["id"]}, "GET")["problem"]) and not forge({"id": a["id"]}, "GET")["on"])
        ok("GPU 种子计算：没选样子或条件读不懂时拒绝", "先选样子" in forge({"start": 1}).get("error", "") and "读不懂" in forge({"start": 1, "quick": "x"}).get("error", "")); ok("没有面板标记不能计算种子", http("/api/forge?start=1&quick=" + RULE, "POST")[0] == 403)
        ok("GPU 搜索：没选样子不能找", "先选样子" in wcall({"start": 1, "card": 1}).get("error", "")); ok("GPU 搜索：拒绝超出范围的进度", "进度" in wcall({"start": 1, **NONE, "mark": "1,0,0"}).get("error", "") and "进度" in wcall({"start": 1, **NONE, "mark": "0,4294967296,0"}).get("error", ""))
    for q in ("x", "100", f"100.{ids}", f"100.{ids}.1", f"2000.{ids}.1.1", f"100.{ids}.g.1"): ok(f"快速搜索：拒绝读不懂的颜色 {q[:6]}…{q[-4:]}", "读不懂" in wcall({"start": 1, "paint": q}).get("error", ""), q[-20:])
    for q in ("", "x", "1.4.0", "0", "1.0", "1.1.0.5", "1.1.-3", "99999999999.1", "1." * 5000 + "1"): ok(f"快速搜索：拒绝读不懂的条件 {q[:12]}", "读不懂" in wcall({"start": 1, "quick": q}).get("error", ""), q[:20])
    ok("没有面板标记不能找拦截机", http("/api/wreck?start=1", "POST")[0] == 403)
    open(T + "/odd", "w").close(); r = wcall({"start": 1}); os.remove(T + "/odd"); ok("外观与游戏里的对不上就不找，并记下差几个", "对不上" in r.get("error", "") and "拦截机外观对不上" in log() and "实际隔 89 个" in log(), (r, log()[-300:]))
    ok("找拦截机：恢复后能找", wreck({}, 5)[1]); wcall({"stop": 1})
    # 飞船的模型和贴图：直接从游戏资源包里取
    def game_file(name): return urllib.request.urlopen(f"http://127.0.0.1:{PORT}/game/{name}", timeout=20).read()
    for name, data in PACKED.items(): ok(f"资源包里的文件原样取出 {name}", game_file(name) == data)
    r = http("/game/test/bad.mbin"); ok("资源包坏了只说读不出", r[0] == 404 and "读不出" in r[1], r)
    for q in ("/game/test/none.mbin", "/game/", "/game/../save.hg", "/game//etc/passwd"): ok(f"没有的文件说没有 {q}", http(q)[0] == 404 and "没有" in http(q)[1], http(q))
    for q in ("/ship.js", "/nms.js", "/wreck.js", "/ship.html"): ok(f"画飞船的程序能取到 {q}", http(q)[0] == 200)
    for q in ("/secret.js", "/../secret.js", "/ships/a.js"): ok(f"不给看别的文件 {q}", http(q)[0] == 404)
    node = shutil.which("node", path=os.environ.get("PATH", "") + ":/opt/homebrew/bin:/usr/local/bin")
    if REAL and node:
        r = subprocess.run([node, R + "/test/ship.mjs", f"http://127.0.0.1:{PORT}"], capture_output=True, text=True, timeout=120)
        for line in r.stdout.splitlines(): ok(line[2:], line[0] == "+")
        ok("用真实游戏文件核对飞船外观", r.returncode == 0 and r.stdout.count("+") >= 5, r.stderr[-600:])
    else: print("跳过  用真实游戏文件核对飞船外观：本机没装游戏或没有 node")
    stand(0, 0, -1); ok("附近没有行星时说明原因", "没有行星" in hot("?range=1000").get("error", ""), hot())
    stand(0, 0)
    # 建造互通：真读一遍模拟游戏里的建造表
    def dive(up=None, v=None): return json.loads(http("/api/dive" + ("" if up is None else f"?up={up}&speed={v}"), "GET" if up is None else "POST", {} if up is None else {"X-NMS-Live": "1"})[1])
    def swim(way):   # 按住一会儿，返回稳定速度、潜艇和陆地车的最高速度
        game(("swim", 0, 0, 0, 0, way)); time.sleep(.6); old = None
        for _ in range(50):   # 电脑忙时帧数少，等速度不再变了才算数
            now = list(map(float, open(T + "/swim").read().split()))
            if now and now[0] == way and now == old: break
            old = now; time.sleep(.1)
        assert now[0] == way; return now[1:]
    near = lambda a, b: abs(a - b) < abs(b) * .02; SLOW = 57.1   # 没装引擎升级时，上浮原速会被最高速度限制压低一点（装了约 61.5）
    r = dive(); ok("升降：读取不改动", r.get("speed") == [85, 62] and r["usual"] == [True, True] and near(swim(-1)[0], -85.2) and near(swim(1)[0], SLOW), r)
    r = dive(0, 1000); ok("下潜：调到 1000，上浮不变", r["speed"] == [1000, 62] and near(swim(-1)[0], -1000) and near(swim(1)[0], SLOW) and swim(1)[1:] == [22, 22], r)
    r = dive(0, 300); ok("下潜：再改按原值算，不叠加", r["speed"][0] == 300 and near(swim(-1)[0], -300), r)
    r = dive(1, 1000); up = swim(1); ok("上浮：调到 1000，最高速度跟着放开", r["speed"] == [300, 1000] and near(up[0], 1000) and up[1] > 400 and up[2] == 22, (r, up))
    ok("上浮：松开或下潜时最高速度还原", swim(0)[1] == 22 and swim(-1)[1] == 22)
    r = dive(1, 100000); ok("上浮：再改按原值算，不叠加", near(swim(1)[0], 100000) and dive(1, 30)["speed"][1] == 30 and near(swim(1)[0], 30) and swim(1)[1] == 22, r)
    for a in ((0, "-1"), (0, "100001"), (1, "x"), (1, ""), (2, 5), ("", 5)): ok(f"升降：拒绝 {a}", not dive(*a)["ok"] and dive()["speed"] == [300, 30])
    ok("升降：没有面板标记不能改", http("/api/dive?up=1&speed=500", "POST")[0] == 403 and dive()["speed"] == [300, 30])
    dive(1, 1000); swim(1); dive(1, 0); r = dive(0, 0); ok("升降：上浮途中还原也恢复原样", r["usual"] == [True, True] and near(swim(1)[0], SLOW) and swim(1)[1] == 22 and near(swim(-1)[0], -85.2), r); swim(0)
    def build(on=None): return json.loads(http("/api/build" + ("" if on is None else f"?on={on}"), "GET" if on is None else "POST", {} if on is None else {"X-NMS-Live": "1"})[1])
    def table(): time.sleep(.1); return open(T + "/parts", "rb").read()
    def part(d, i): d = d[i * 0x2B8:][:0x2B8]; return lambda at: int.from_bytes(d[at:at + 4], "little") if at < 0x28C else d[at]
    WALL, CUBE, BOX, DECAL, GARAGE, HULL, PORTAL, NEWP, FLAG = range(9); raw = table(); r = build()
    ok("建造互通：默认全关，查看不改动", r["ok"] and r["on"] == 0 and r["total"] == 18 and len(r["parts"]) == 16 and r["times"] == 1 and r["menu"] == r["lost"] == "" and r["loose"] == "" and table() == raw, r)
    r = build(1); d = table(); p_ = [part(d, i) for i in range(8)]
    ok("建造互通：摆放地点放开，例外保留", r["on"] == 1 and all(p_[WALL](a) == 1 for a in (0x28C, 0x28D, 0x28F, 0x291, 0x294, 0x295, 0x297, 0x2A8, 0x2A9)) and p_[PORTAL](0x291) == part(raw, PORTAL)(0x291) and p_[GARAGE](0x28F) == 0 and p_[HULL](0x28D) == 0 and p_[HULL](0x28F) == 1 and p_[HULL](0x28E) == 1, r)
    ok("建造互通：没打开的不动", all(p_[i](a) == part(raw, i)(a) for i in range(8) for a in (0x254, 0x270, 0x278, 0x290, 0x293, 0x296, 0x298, 0x29B, 0x29C, 0x2A5, 0x2AC)))
    build(2); d = table(); ok("建造互通：缩放旋转，预制房间不缩放", [part(d, i)(0x29C) for i in (WALL, CUBE, BOX, DECAL)] == [1, 0, 0, 1] and part(d, CUBE)(0x29B) == 1 and part(d, WALL)(0x28F) == 0)
    build(4); d = table(); text = lambda i, at: d[i * 0x2B8 + at:][:32].rstrip(b"\0")
    ok("建造互通：换色换材质补上默认组，不覆盖自己的", part(d, WALL)(0x298) == part(d, WALL)(0x299) == 1 and text(WALL, 0x58) == b"COLOUR_DEFAULT" and text(CUBE, 0x58) == b"OWN_COLOUR" and text(WALL, 0x118) == b"MATERIAL_DEFAULT")
    build(8); d = table(); most = lambda i: [part(d, i)(a) for a in (0x254, 0x25C, 0x270, 0x274, 0x278)]
    ok("建造互通：取消上限，储物箱和舰体件保留", most(DECAL) == [0] * 5 and most(BOX)[:3] == [5] * 3 and most(HULL) == [5] * 5 and most(GARAGE) == [0, 0, 0, 0, 9], (most(DECAL), most(BOX), most(HULL), most(GARAGE)))
    build(16); d = table(); ok("建造互通：拆除时保留装饰，贴花除外", part(d, WALL)(0x2A5) == part(d, WALL)(0x2AC) == 0 and part(d, DECAL)(0x2A5) == 1)
    build(32); d = table(); ok("建造互通：空间站外部", part(d, WALL)(0x296) == 1 and part(d, PORTAL)(0x296) == 0 and part(d, WALL)(0x291) == 0)
    ALL = 65535; build(ALL); used = [*range(0x20, 0x24), *range(0x4C, 0x58), *range(0x58, 0x78), *range(0x118, 0x138), *range(0x1E8, 0x1F4), *range(0x24C, 0x250), *range(0x254, 0x260), *range(0x270, 0x27C), *range(0x28C, 0x2B0)]; d = table()
    ok("建造互通：只碰该碰的位置", d != raw and all(a == b for k, (a, b) in enumerate(zip(d, raw)) if k % 0x2B8 not in used))
    ok("建造互通：刷新页面能读到当前开关", build()["on"] == ALL)
    r = build(0); ok("建造互通：关闭后逐字节还原", r["on"] == 0 and table() == raw)
    for n in ("-1", "65536", "x", ""): ok(f"建造互通：拒绝开关值 {n or '空'}", "开关不对" in build(n).get("error", "") and table() == raw)
    # 对照原模组补上的：菜单分类、特例、作物、电力、倍数、护卫舰上限
    REFINER, CRATE, POT, PAD, CROP, BIO, EM, SILO, PARAGON = range(9, 18)
    def menu():
        table(); a, *b = open(T + "/menu").read().splitlines(); return [float(v) for v in a.split()], {l.split()[0]: l.split()[1:] for l in b}
    def more(q): return json.loads(http("/api/build?" + q, "POST", {"X-NMS-Live": "1"})[1])
    was, plain = menu(); num4 = lambda i, at: part(table(), i)(at)
    build(1); now, g = menu()
    ok("货船菜单：被藏起来的补上货船分类，看得见的不加", g["BUILD_REFINER2"] == ["BASE_TECH/TECHTECH", "FREIGHTER_TECH/FRE_TECH_OTHER"] and g["PLANTPOT"][1:] == ["FREIGHTER_BIO/FRE_PLANTS"] and all(g[k] == plain[k] for k in ("T_WALL", "CONTAINER0", "GARAGE_B", "BASE_FLAG", "NEW_PART", "B_COK_A")), g)
    ok("货船菜单：分组变了就重建索引，条数对得上", now[0] == 2 + sum(map(len, g.values())) > was[0] and now[1] == was[1] + 1, (was, now))
    build(3); ok("货船菜单：分组没变不重建", menu()[0][1] == now[1])
    build(1 << 8); g = menu()[1]; d = table()
    ok("上货船：储物箱和载具平台", g["CONTAINER0"][1:] == ["FREIGHT_LEGACY/FREIGHTERLEGACY"] and g["GARAGE_B"][1:] == ["FREIGHTER_TECH/FRE_TECH_OTHER"] and [part(d, i)(0x28F) for i in (CRATE, GARAGE, WALL)] == [1, 1, 0] and g["BUILD_REFINER2"] == plain["BUILD_REFINER2"], g)
    build(8); ok("取消上限：停机坪每个基地 12 个，护卫舰不限", [num4(PAD, a) for a in (0x270, 0x254)] == [12, 0])
    build(8 | 1 << 11); d = table(); ok("数量完全不限：储物箱、舰体件也放开", [part(d, i)(a) for i in (BOX, HULL, PAD, GARAGE) for a in (0x254, 0x25C, 0x270, 0x274, 0x278)] == [0] * 20)
    build(1 << 7); d = part(table(), CROP); ok("作物不限生态：类型、生态、野外、连接距离", (d(0x258), d(0x24C), d(0x290), menu()[0][3]) == (0, 16, 0, 100) and part(table(), WALL)(0x24C) == 0)
    build(1 << 9); ok("预制房间也能缩放，基地电脑除外", [num4(i, 0x29C) for i in (CUBE, BOX, FLAG, WALL)] == [1, 1, 0, 0])
    build(1 << 13); ok("电磁发电机不挑热点", (num4(EM, 0x4C), num4(EM, 0x50)) == (0, 250))
    r = more("times=5"); ok("产量倍数：开关不变，发电机和储罐都乘", r["on"] == 1 << 13 and r["times"] == 5 and num4(EM, 0x50) == 1250 and num4(SILO, 0x54) == 7200000 and menu()[0][4] == 250, r)
    r = more("times=10"); ok("产量倍数：按原值算，储量封顶", num4(EM, 0x50) == 2500 and num4(SILO, 0x54) == 9999999 and menu()[0][4] == 500, r)
    ok("产量倍数：改开关时保持", build(0)["times"] == 10 and num4(EM, 0x50) == 10 and num4(EM, 0x4C) == 1)
    build(1 << 15); ok("连接距离加大", num4(PARAGON, 0x20) == int.from_bytes(struct.pack("<f", 100000), "little"))
    build(ALL); more("times=1"); build(0); now, g = menu()
    ok("全部关掉后表、分组、连接都还原", table() == raw and g == plain and now[0] == was[0] and now[3:] == was[3:], (was, now))
    for q in ("times=0", "times=101", "times=x", "times=", "on=70000&times=2"): ok(f"产量倍数：拒绝 {q}", not more(q)["ok"] and build()["times"] == 1 and table() == raw)
    def ship(v=None): return json.loads(http("/api/ship" + ("" if v is None else f"?limit={v}"), "GET" if v is None else "POST", {} if v is None else {"X-NMS-Live": "1"})[1])
    ok("护卫舰上限：查看不改动", ship() == {"ok": True, "limit": 100, "usual": 100} and menu()[0][2] == 100)
    ok("护卫舰上限：改成 5000 再改成 300", ship(5000)["limit"] == 5000 and menu()[0][2] == 5000 and ship(300)["usual"] == 100 and menu()[0][2] == 300)
    for v in ("-1", "100001", "x", ""): ok(f"护卫舰上限：拒绝 {v or '空'}", not ship(v)["ok"] and ship()["limit"] == 300)
    ok("面板报错进日志：每次操作失败都记", log().count("面板报错 /api/ship：") == 4 and "上限要在 1 到 100,000 之间" in log())
    seen = log().count("面板报错 /api/rolls："); again = [json.loads(http("/api/rolls")[1]) for _ in range(3)]
    ok("面板报错进日志：刷新出的同一个报错只记一次", not any(r["ok"] for r in again) and log().count("面板报错 /api/rolls：") == seen + 1, (seen, again[0]))
    ok("护卫舰上限：没有面板标记不能改", http("/api/ship?limit=5", "POST")[0] == 403 and ship()["limit"] == 300)
    ok("护卫舰上限：恢复原样", ship(0)["limit"] == 100 and menu()[0][2] == 100)
    # 放宽摆放判定：模拟游戏照真实的样子判定，看最后预览和放下用的结果

    def place(part, base, why, how=0, weight=0):
        if os.path.exists(T + "/placed"): os.remove(T + "/placed")
        game(("place", part, base, why, how, weight, "A"))
        for _ in range(100):
            if os.path.exists(T + "/placed"): break
            time.sleep(.02)
        _, got, text, wire, probes, reg, upset = open(T + "/placed").read().split()
        assert probes == "1" and reg == "7.5" and upset == "0", f"别的线程的寄存器被弄乱 {upset} 次" if upset != "0" else (probes, reg)
        return int(got), int(text), float(wire)
    EVERY = range(0x1A); PLANET, STATION, SHIP = 0, 0x10, 0xC
    ok("放宽判定：没打开时原样", all(place(NEWP, PLANET, w)[0] == w for w in (0, 1, 0xB, 0x11, 0x16, 0x19)) and place(NEWP, PLANET, 0x16)[2] == 200)
    r = build(64); d = table()
    ok("放宽判定：改表只关碰撞和玩家检查，舰体件除外", r["on"] == 64 and [part(d, i)(0x29E) for i in (WALL, HULL)] == [part(d, i)(0x29F) for i in (WALL, HULL)] == [0, 1] and r["parts"][6] == 17 and all(a == b for k, (a, b) in enumerate(zip(d, raw)) if k % 0x2B8 not in (0x29E, 0x29F)), r)
    LOOSE = {1, 0xB, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x19}
    got = {w: place(NEWP, PLANET, w)[:2] for w in EVERY}
    ok("放宽判定：该放开的放开，其余保留原因", all(got[w] == ((0x1A, 0) if w in LOOSE else (w, 120)) for w in EVERY), got)
    ok("放宽判定：空间站和不在基地时也放开飞船过近", place(NEWP, STATION, 0x16)[0] == place(NEWP, -1, 0x16)[0] == 0x1A)
    ok("放宽判定：护卫舰和舰体件不碰", [place(NEWP, SHIP, w)[0] for w in (0x11, 0x16)] == [0x11, 0x16] and place(HULL, PLANET, 0x11)[0] == 0x11)
    ok("放宽判定：基地电脑只放宽飞船这类", [place(FLAG, PLANET, w)[0] for w in (0x16, 0x17, 0xB, 0x19)] == [0x1A, 0x1A, 0xB, 0x19])
    ok("放宽判定：这里不许建的部件不放开", place(NEWP, PLANET, 0xB, 1)[0] == 0xB and place(NEWP, PLANET, 1, 1)[0] == 1)
    ok("放宽判定：被盖住的材料不足仍然拦下", [place(NEWP, PLANET, 0xB, h)[0] for h in (2, 2 | 4, 2 | 16, 2 | 64, 32)] == [0xB, 0x1A, 0x1A, 0x1A, 0xB])
    ok("放宽判定：被盖住的总量到顶仍然拦下", [place(NEWP, PLANET, 0xB, 0, n)[0] for n in (0x5207, 0x5208)] == [0x1A, 0xB])
    ok("放宽判定：没走到判定时放回原值", place(NEWP, PLANET, 0x16, 8)[0] == 0x12)
    ok("放宽判定：电线长度放开，关掉还原", place(NEWP, PLANET, 0xC)[2] == 100000 and build(1)["on"] == 1 and place(NEWP, PLANET, 0x16)[::2] == (0x16, 200))
    build(64); ok("放宽判定：关掉再打开仍有效", place(NEWP, PLANET, 0x16)[0] == 0x1A); build(0)
    ok("放宽判定：全部关闭后还原", place(NEWP, PLANET, 0x16)[::2] == (0x16, 200) and table() == raw)
    ok("没有面板标记不能改建造", http("/api/build?on=1", "POST")[0] == 403 and table() == raw)
    ok("没有面板标记不能改货币", http("/api/money?kind=0&value=1", "POST")[0] == 403 and wallet()[0] == 5)
    ok("没有面板标记不能修复", http("/api/repair?choice=5&sub=1&all=1", "POST")[0] == 403)
    ok("没有面板标记的修改被拒", http("/api/set?choice=0&sub=-1&x=0&y=0&id=FUEL1&amount=1", "POST")[0] == 403)
    ok("外部域名访问被拒", http("/api/state", headers={"Host": "evil.example"})[0] == 403)
    ok("面板与物品库可访问", http("/")[0] == 200 and len(json.loads(http("/items.json")[1])) > 5000)
    ok("不能读取其他文件", http("/../log")[0] == 404)
    page = http("/")[1]; names = re.findall(r"^(?:async )?function (\w+)|^(?:let|const|class) (\w+)", page, re.M); names = [a or b for a, b in names]; twice = {n for n in names if names.count(n) > 1}; ok("页面里没有重名的函数（后面的会悄悄盖掉前面的）", len(names) > 80 and not twice, twice)
    if shutil.which("node"):
        open(T + "/page.js", "w").write("\n".join(re.findall(r"<script[^>]*>(.*?)</script>", page, re.S))); r = subprocess.run([shutil.which("node"), "--check", T + "/page.js"], capture_output=True, text=True); ok("面板的脚本没有写错（重名、漏括号会让整个面板打不开）", r.returncode == 0, r.stderr[:300])
    ok("游戏仍在运行", p.poll() is None)
    if keep:
        print(f"模拟面板 http://127.0.0.1:{PORT} 进程 {p.pid}", flush=True); p.wait()
    if not keep:
        p.terminate(); p.wait()
        time.sleep(1.1)
        p = subprocess.Popen([inst + "/launch", exe], env={**env, "MOCK_NEWBIE": "1", "MOCK_ODD_PART": "1"}, stdout=subprocess.DEVNULL)
        for _ in range(100):
            try: g = json.loads(http("/api/state")[1]); break
            except OSError: time.sleep(.05)
        ok("没有货船和载具时不显示", [i["key"] for i in g["groups"]] == ["suit", "ship0", "ship1", "tool0", "tool1", "tool2"], g)
        r = post("set", 7, -1, 1, 0, id="CASING", amount=1)
        ok("没有货船时拒绝修改", r["error"] == "还没有货船", r)
        ok("没有货船时拒绝改贮藏箱", not post("set", 12, -1, 1, 0, id="CASING", amount=1)["ok"])
        raw = open(T + "/parts", "rb").read(); r = build(127); ok("建造表认不出来时一个字节都不改", "认不出来" in r.get("error", "") and table() == raw, r)
        ok("没有载具时拒绝修改", not post("set", 10, 2, 1, 0, id="CASING", amount=1)["ok"])
finally:
    if p.poll() is None: p.terminate(); p.wait()
    if bad: print("\n日志：\n" + log())
    shutil.rmtree(T)
print(f"\n{'全部通过' if not bad else '失败 ' + str(len(bad)) + ' 项：' + '、'.join(bad)}")
sys.exit(bool(bad))
