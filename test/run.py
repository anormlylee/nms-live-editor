"""离线测试：用模拟游戏走通 启动程序 -> 模块 -> 网页接口。不接触真实游戏和真实存档。"""
import json, os, shutil, subprocess, sys, tempfile, time, urllib.error, urllib.parse, urllib.request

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
exe = os.path.join(app, "No Man's Sky")
subprocess.run(["clang", "-arch", "arm64", "-dynamiclib", "-install_name", "@loader_path/libsteam_api.dylib", "-o", app + "/libsteam_api.dylib", R + "/test/mock_steam.c"], check=True)
subprocess.run(["clang++", "-std=c++17", "-O1", "-arch", "arm64", "-Wl,-export_dynamic", "-o", exe, R + "/test/mock_game.cpp", app + "/libsteam_api.dylib"], check=True)
shutil.copy(R + "/launch", inst); shutil.copy(R + "/build/nmslive.dylib", inst + "/build"); shutil.copytree(R + "/web", inst + "/web")
env = {"HOME": T, "PATH": "/usr/bin:/bin", "NMS_LIVE_MOCK": "1", "NMS_LIVE_PORT": str(PORT), "NMS_LIVE_SAVES": T + "/saves", "NMS_LIVE_LOG": T + "/log"}
log = lambda: open(T + "/log").read()

def http(path, method="GET", headers=None):
    q = urllib.request.Request(f"http://127.0.0.1:{PORT}{path}", method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(q, timeout=8) as r: return r.status, r.read().decode()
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
    time.sleep(.5); s2 = json.loads(http("/api/status")[1])
    ok("忽略非每帧更新的调用", 5 < s2["frames"] - s["frames"] < 60, (s, s2))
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
    ok("没有面板标记的修改被拒", http("/api/set?choice=0&sub=-1&x=0&y=0&id=FUEL1&amount=1", "POST")[0] == 403)
    ok("外部域名访问被拒", http("/api/state", headers={"Host": "evil.example"})[0] == 403)
    ok("面板与物品库可访问", http("/")[0] == 200 and len(json.loads(http("/items.json")[1])) > 5000)
    ok("不能读取其他文件", http("/../log")[0] == 404)
    ok("游戏仍在运行", p.poll() is None)
    if keep:
        print(f"模拟面板 http://127.0.0.1:{PORT} 进程 {p.pid}", flush=True); p.wait()
    if not keep:
        p.terminate(); p.wait()
        time.sleep(1.1)
        p = subprocess.Popen([inst + "/launch", exe], env={**env, "MOCK_NEWBIE": "1"}, stdout=subprocess.DEVNULL)
        for _ in range(100):
            try: g = json.loads(http("/api/state")[1]); break
            except OSError: time.sleep(.05)
        ok("没有货船和载具时不显示", [i["key"] for i in g["groups"]] == ["suit", "ship0", "ship1", "tool0", "tool1", "tool2"], g)
        r = post("set", 7, -1, 1, 0, id="CASING", amount=1)
        ok("没有货船时拒绝修改", r["error"] == "还没有货船", r)
        ok("没有货船时拒绝改贮藏箱", not post("set", 12, -1, 1, 0, id="CASING", amount=1)["ok"])
        ok("没有载具时拒绝修改", not post("set", 10, 2, 1, 0, id="CASING", amount=1)["ok"])
finally:
    if p.poll() is None: p.terminate(); p.wait()
    if bad: print("\n日志：\n" + log())
    shutil.rmtree(T)
print(f"\n{'全部通过' if not bad else '失败 ' + str(len(bad)) + ' 项：' + '、'.join(bad)}")
sys.exit(bool(bad))
