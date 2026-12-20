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
    return re.sub(r"\s+", " ", re.sub(r"<[^>]*>", "", s or "")).strip()

zh, out = load("lang/zh-CN.json"), []
for name, cat in CATS.items():
    for i in load(name + ".json"):
        if not i.get("Id") or len(i["Id"]) > 15:
            continue
        cn = clean(zh.get(i.get("Name_LocStr") or ""))
        sub = clean(zh.get(i.get("Subtitle_LocStr") or ""))
        en = clean(i.get("Name"))
        out.append([i["Id"], cn or en or i["Id"], "" if "%" in sub else sub, cat, en])
path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "web", "items.json")
with open(path, "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, separators=(",", ":"))
print(len(out), "件，", os.path.getsize(path) // 1024, "KB")
