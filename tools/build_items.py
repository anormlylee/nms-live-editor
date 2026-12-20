"""生成 web/items.json。资料来自开源存档编辑器 NMSE（AGPL-3.0）。
用法：python3 -I tools/build_items.py [已下载资料的目录]；不给目录就现下载。"""
import json, os, re, sys, urllib.parse, urllib.request

BASE = "https://raw.githubusercontent.com/vectorcmdr/NMSE/HEAD/Resources/json/"
CATS = {"Raw Materials": "原料", "Products": "制造品", "Constructed Technology": "制造品", "Trade": "贸易品",
        "Curiosities": "珍奇物品", "Food": "食物", "Fish": "鱼类", "Technology": "科技", "Upgrades": "升级模块",
        "Technology Module": "科技模块", "Exocraft": "载具", "Starships": "飞船", "Corvette": "护卫舰部件",
        "Buildings": "建筑", "Station": "空间站", "Others": "其他"}
src = sys.argv[1] if len(sys.argv) > 1 else None

def load(name):
    if src:
        with open(os.path.join(src, os.path.basename(name)), encoding="utf-8") as f:
            return json.load(f)
    with urllib.request.urlopen(BASE + urllib.parse.quote(name), timeout=300) as r:
        return json.load(r)

def clean(s):
    return re.sub(r"\s+", " ", re.sub(r"<[^>]*>|%NAME%", "", s or "")).strip()

# 装上后的升级模块资料里只有英文名，按英文名对应到中文的模块或科技
EXTRA = {"multi-tool": "护卫武器碎片", "exosuit": "套装模块", "movement system": "运动系统", "defence systems": "防御系统", "exocraft boosters": "强化艇推进",
         "expedition speed control": "舰队速度控制", "expedition efficiency control": "舰队燃料控制", "expedition defences control": "舰队战斗控制",
         "expedition trade control": "舰队交易控制", "expedition scientific control": "舰队探索控制", "expedition mining control": "舰队开采控制"}
GRADE = {"Illegal": "违禁", "SeaTrash": "打捞品"}

def name_upgrades(rows):
    known = {}
    for i in rows:
        if not i[0].startswith("UP_"):
            known.setdefault(i[4].lower(), i[1])
    for i in rows:
        m = i[0].startswith("UP_") and re.match(r"(.*?)(?: (?:(\w)-Class|(Illegal|SeaTrash)) Upgrade)?$", i[4])
        if not m:
            continue
        base = m[1].lower()
        cn = EXTRA.get(base) or known.get(base + " module") or known.get(base)
        if cn:
            i[1] = (cn if cn.endswith(("模块", "碎片")) else cn + "模块") + (f"，{m[2]} 级" if m[2] else f"，{GRADE[m[3]]}" if m[3] else "")

zh, out = load("lang/zh-CN.json"), []
for name, cat in CATS.items():
    for i in load(name + ".json"):
        if not i.get("Id") or len(i["Id"]) > 15:
            continue
        cn = clean(zh.get(i.get("Name_LocStr") or ""))
        sub = clean(zh.get(i.get("Subtitle_LocStr") or ""))
        en = clean(i.get("Name"))
        out.append([i["Id"], cn or en or i["Id"], "" if "%" in sub else sub, cat, en])
name_upgrades(out)
path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "web", "items.json")
with open(path, "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, separators=(",", ":"))
print(len(out), "件，", os.path.getsize(path) // 1024, "KB")
