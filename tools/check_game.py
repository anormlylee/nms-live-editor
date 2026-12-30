"""游戏更新后先跑这个：不启动游戏，只读核对程序里的函数名和数据位置是否仍与模块匹配。"""
import array, bisect, os, re, subprocess, sys, tempfile

APP = os.path.expanduser("~/Library/Application Support/Steam/steamapps/common/No Man's Sky/No Man's Sky.app/Contents/MacOS/No Man's Sky")
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
names = set(re.findall(r'"(_Z\w+|gApplication|gGcPlayerGlobals|gGcBuildingGlobals|gGcVehicleGlobals|gGcBuildableShipGlobals|kpacStatsTypeNameList)"', open(ROOT + "/src/nmslive.cpp", encoding="utf-8").read()))
text = {n for n in names if "FrontendTextInput" in n or "SteamUtilsv" in n}   # 中文输入用的，对不上只停用这一项
chat = {n for n in names if "InputManager" in n or "TextChatInput" in n}         # 聊天框中文输入用的，对不上只停用聊天框
hot = {n for n in names if re.search("RegionHotspots|CameraManager|UpdateMineralViewUI|SunRotationAxis|cGcSolarSystem5GetUA", n)}   # 找热点用的，对不上只停用这一项
far = {n for n in names if re.search("CheckUAIsValid|SolarSystemData18ClassPointerCreate|AttributesData11SetDefaults|WonderUtils|PlanetGenerator17GenerateQueryInfo", n)}   # 按符文查别的星球用的，对不上只停用这一项
seek = {n for n in names if re.search("13ClassifyVoxel|18ClassifyStarSystem|13cGcPlanetData11SetDefaults|PlanetGenerator(8ReseedTo|14GenerateBasics|15GenerateWeather|20GenerateScreenFilter|18GenerateSubstances|22GenerateTerrainSetting|15GenerateTerrainE|22GenerateColourPalettes|11GenerateSky|13GenerateWater|17DeriveWaterColour|12GenerateInfo)", n)}   # 找行星用的，对不上只停用这一项
build = {n for n in names if re.search("cGcBaseBuilding|16BaseObjectLimits", n)}   # 基地建造互通用的，对不上只停用这一项
loose = {n for n in names if re.search("UpdatePlacementMode|16SetValidPosition|BuildingManager10GetProduct|15GetNumBuildable|14IsCraftingFree|gGcBuildingGlobals", n)}   # 放宽摆放判定用的，对不上只停用这一个开关
dive = {n for n in names if re.search("cGcVehicleComponent(23UpdateUnderwaterControl|13UpdateControl|E12GetComponent|E16GetNumComponents)|gGcVehicleGlobals", n)}   # 潜艇升降速度用的，对不上只停用这一项
menu = {n for n in names if re.search("cGcBuildMenu(7Prepare|19BuildBuildingGroups)|cGcQuickMenu|cGcHUDManager|13GetHUDManager", n)}   # 货船菜单补分类用的，对不上只停用这一项
ship = {n for n in names if re.search("GetCorvetteComplexityLimit|gGcBuildableShipGlobals", n)}   # 护卫舰部件上限用的，对不上只停用这一项
wreck = {n for n in names if re.search("SolarSystemGenerator(16GenerateLocators|8Generate|15GenerateInfomap)|19GenerateInhabitants", n)}   # 找拦截机用的，对不上只停用这一项
gala = {n for n in names if "GenerateGalaxyName" in n}   # 银河系的名字，取不到只显示编号
build -= loose; names -= gala | wreck | text | chat | hot | far | seek | build | loose | dive | menu | ship
with tempfile.TemporaryDirectory() as t:
    thin = t + "/nms"
    subprocess.run(["lipo", APP, "-thin", "arm64", "-output", thin], check=True)
    sym, every = {}, []
    for l in subprocess.run(["dyld_info", "-exports", thin], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"\s+(0x[0-9A-F]+)\s+_(\S+)", l)
        if m:
            every.append(int(m[1], 16))
            if m[2] in names | gala | wreck | text | chat | hot | far | seek | build | loose | dive | menu | ship: sym[m[2]] = int(m[1], 16)
    missing = names - sym.keys()
    # 中文输入：游戏开始输入时调 Steam 第 0xA0 格，收到结束时调第 0xB0 格；等待状态在 0x678，“用自己的键盘”在 0xDFC
    tlost = sorted(text - sym.keys())
    if not tlost:
        f = open(thin, "rb")
        for n, size, want in (("_ZN20cGcFrontendTextInput5StartERK14cTkFixedStringILi64EcES3_bj", 0x140, (0xF9405108, 0xB9067A68, 0x3937F274)),
                              ("_ZN20cGcFrontendTextInput6UpdateEv", 0x50, (0xB9467808, 0x3977F008)),
                              ("_ZN20cGcFrontendTextInput19OnTextInputReceivedEP27GamepadTextInputDismissed_t", 0x60, (0x39400028, 0xF9405908, 0x52802002)),
                              ("_ZN20cGcFrontendTextInputC2Ev", 0x60, (0x52805941, 0xA9012000))):
            f.seek(sym[n]); w = array.array("I", f.read(size)); tlost += [f"{n} 的指令"] if any(v not in w for v in want) else []
        f.close()
    # 聊天框：设备管理器（输入管理器后 8 字节）每帧把待处理字符列表拼成文字，聊天框读这段文字并设“键盘文字输入中”
    clost = sorted(chat - sym.keys())
    if not clost:
        f = open(thin, "rb")
        for n, size, want in (("_ZN15cTkInputManager6UpdateEf", 0x40, (0x91002000,)),
                              ("_ZN21cTkInputDeviceManager6UpdateEf", 0x480, (0xB941EE68, 0xF940FA74, 0x91084261)),
                              ("_ZN16cGcTextChatInput6UpdateEf", 0x400, (0x39C8BC08, 0x3900E015))):
            f.seek(sym[n]); w = array.array("I", f.read(size)); clost += [f"{n} 的指令"] if any(v not in w for v in want) else []
        f.close()
    # 找热点：分析面甲取“离玩家最近的行星和它的位置”的指令，以及热点结构里产地、种类、等级、半径的位置
    hlost = sorted(hot - sym.keys())
    if not hlost:
        f = open(thin, "rb")
        for n, size, want in (("_ZN13cGcBinoculars19UpdateMineralViewUIEP12cGcNGuiLayer", 0x300, (0x91496008, 0xF9705108, 0x91546109, 0xB956D129, 0xB9654508, 0x52922E0A, 0x72A001AA, 0x91434109, 0x3DE8C120)),
                              ("_ZN17cGcRegionHotspots17GetNearbyHotspotsEmRK10cTkVector3RN5TkStd9tk_vectorINS_8sHotspotELin1ENS3_12stack_bufferIS5_Li16EEEEE", 0x49C, (0xBD436100,)),
                              ("_ZN17cGcRegionHotspots15GenerateHotspotEmfiiR14cTkPersonalRNGRNS_8sHotspotE", 0x358, (0xB9002269, 0xB9002668, 0xBD003265, 0xBD001268))):
            f.seek(sym[n]); w = array.array("I", f.read(size)); hlost += [f"{n} 的指令 {v:08X}" for v in want if v not in w]
        f.close()
    # 按符文查别的星球：行星生成器和生成参数的位置，以及概况里生态、三种矿物的位置
    flost = sorted(far - sym.keys())
    if not flost:
        f = open(thin, "rb")
        for n, size, want in (("_ZN14cGcWonderUtils40GenerateSystemAndPlanetDataFromDiscoveryERKmR18cGcSolarSystemDataR28cGcGalaxyAttributesAtAddressRiR30cGcPlanetGenerationWonderQuery", 0x7C, (0x91548908, 0x912CC100, 0x52800B09, 0x5284300A)),
                              ("_ZN18cGcPlanetGenerator17GenerateQueryInfoER21PlanetGenerationQueryRK28cGcPlanetGenerationInputDatamb", 0x10FC, (0x29102668, 0x3C888260, 0x3C898260, 0x3C8A8260))):
            f.seek(sym[n]); w = array.array("I", f.read(size)); flost += [f"{n} 的指令 {v:08X}" for v in want if v not in w]
        f.close()
    # 基地建造互通：建造表的位置、条数、每条大小、默认配色材质，以及各项规则读的位置
    blost = sorted(build - sym.keys())
    if not blost:
        f = open(thin, "rb")
        for n, size, want in (("Manager9ConstructEv", 0x9B0, (0xF9403268, 0xF940E508, 0xB941D118, 0x5280571A, 0x394A6388, 0x394A6788, 0xF940ED09, 0xF940D509, 0xF8458D09, 0x91046388)),
                              ("CanGenerallyBuildObject", 0x348, (0x394A3E89, 0x394A468F, 0x394A5289, 0x394A568A, 0x394A5A8B, 0x394A3691)), ("CheckPlacementAllowed", 0x11D8, (0x394A5D09, 0x394A3108)),
                              ("CheckSurfacePlacementRules", 0x408, (0x394AA308, 0x394AA708)), ("UpdateLoadPlaceholder", 0x644, (0x394A7108,)), ("DeleteBaseBuildingObject", 0x270, (0x394AB117,)),
                              ("UpdateLimits", 0x78C, (0xB9427828, 0xB9427428, 0x910972A9, 0x9109C2A8, 0x910952A8))):
            f.seek(sym[next(k for k in build if n in k)]); w = array.array("I", f.read(size)); blost += [f"{n} 的指令 {v:08X}" for v in want if v not in w]
        f.close()
    # 放宽摆放判定：判定函数开头经导入表调用系统的栈检查，结果写在 0x368；判定里读摆放对象、材料、基地总量、电线长度的位置
    plost = sorted(loose - sym.keys())
    if not plost and not blost:
        f = open(thin, "rb"); full = lambda part: next(k for k in loose | build if part in k)
        for n, size, want in (("UpdatePlacementMode", 0x330, (0x52800328, 0xB9036A68)), ("SetValidPosition", 0x78, (0x52800348, 0xB9036808, 0x390DB01F, 0x390FAC1F, 0xB903EC1F)),
                              ("CheckPlacementAllowed", 0x11D8, (0x79488A75, 0xF9405668, 0x39428668, 0xB9444A68, 0xF942AE61, 0x9115A269, 0x52955A08, 0x914C4408, 0x91340100, 0x914C5808, 0x795D1916,
                                                                 0xF9474908, 0xB9423D09, 0x529A087A, 0x72A0003A, 0xB9431509, 0xB9431108, 0x528A40E8, 0x528C34E8, 0xBD4B42A1))):
            f.seek(sym[full(n)]); w = array.array("I", f.read(size)); plost += [f"{n} 的指令 {v:08X}" for v in want if v not in w]
        at = sym[full("UpdatePlacementMode")]; f.seek(at); w = array.array("I", f.read(64)); f.close()
        i = next((i for i in range(14) if w[i] & 0x9F00001F == 0x90000010 and w[i + 1] & 0xFFC003FF == 0xF9400210 and w[i + 2] == 0xD63F0200), None)
        saved = any(b & 0xFFC003FF == 0x910003FD and a & 0xFFC07FFF == 0xA9007BFD and b >> 10 & 0xFFF == (a >> 15 & 0x7F) * 8 for a, b in zip(w[:i or 0], w[1:i or 0]))
        if i is None or not saved: plost += ["摆放判定的开头"]
        else:
            page = (w[i] >> 5 & 0x7FFFF) << 2 | w[i] >> 29 & 3; page -= (page & 1 << 20) << 1
            slot = (at + 4 * i & ~0xFFF) + (page << 12) + (w[i + 1] >> 10 & 0xFFF) * 8
            binds = subprocess.run(["dyld_info", "-fixups", thin], capture_output=True, text=True).stdout
            base = int(re.search(r"segname __TEXT\n\s+vmaddr (0x[0-9a-f]+)", subprocess.run(["otool", "-l", thin], capture_output=True, text=True).stdout)[1], 16)
            if not any(re.search(rf"0x0*{a:X}\s+bind\s+\S*/___chkstk_darwin", binds) for a in (slot, slot + base)): plost += ["导入表里的栈检查"]
    # 货船菜单补分类：两处调用前算位置的指令要一模一样，重建函数里分类索引的位置
    mlost = sorted(menu - sym.keys())
    if not mlost:
        f = open(thin, "rb"); full = lambda part: sym[next(k for k in menu if part in k)]
        for n, size, to, a, b in (("cGcHUDManager7Prepare", 0x1000, "cGcQuickMenu7Prepare", 0x91455268, 0x910BC100), ("cGcQuickMenu7Prepare", 0x100, "cGcBuildMenu7Prepare", 0x5295E808, 0x8B080260)):
            at = full(n); f.seek(at); w = array.array("I", f.read(size)); hit = [i for i in range(2, len(w)) if w[i] >> 26 == 0x25 and at + 4 * i + ((w[i] & 0x3FFFFFF ^ 0x2000000) - 0x2000000) * 4 == full(to)]
            if not hit or (w[hit[0] - 2], w[hit[0] - 1]) != (a, b): mlost.append(f"{n} 的调用")
        f.seek(full("19BuildBuildingGroups")); mlost += [] if 0x52838817 in array.array("I", f.read(0x80)) else ["分类索引"]; f.close()
    # 护卫舰部件上限：在全局参数的 0x468
    wlost = sorted(ship - sym.keys())
    if not wlost:
        f = open(thin, "rb"); f.seek(sym[next(n for n in ship if "Limit" in n)]); wlost += [] if 0xB9446900 in array.array("I", f.read(16)) else ["上限的位置"]; f.close()
    # 潜艇升降速度：下潜、上浮推力在载具全局参数的 0xE0C、0xE18，参数表在组件的 0x40，最高速度在表的 0x388、水下推力在 0x390，升降输入在组件的 0x168C
    dlost = sorted(dive - sym.keys())
    if not dlost:
        f = open(thin, "rb"); f.seek(sym[next(n for n in dive if "23Update" in n)]); w = array.array("I", f.read(0x1754))
        dlost += [k for k, at, v in (("下潜推力", 0xBC8, 0xBD4E0F21), ("上浮推力", 0xB4C, 0x91386328), ("参数表", 0x89C, 0xF9402268), ("最高速度", 0x8A4, 0x52807109)) if w[at // 4] != v]
        f.seek(sym[next(n for n in dive if "13Update" in n)]); w = array.array("I", f.read(0x1400)); f.close()
        dlost += [k for k, v in (("升降输入", 0xBD168E60), ("水下推力", 0xBD439100)) if v not in w]
    # 找行星：各生成步骤把彩虹、风暴、天空、浪花写在行星资料的哪里，种子和紫色星系编号段的位置；完整算法里抄写生态、大小、恒星、地形编号和水面高度的位置
    # 找拦截机：随机数在星系生成器的 0x510，定位点列表在 0x500，避让范围在 0x6B4，附加行星数在星系资料的 0x2548，外观种子在星系资料的 0x2490、种族在 0x2534，建筑密度在行星资料的 0x3528，星系生成器在星系的 0x523740
    wrlost = sorted(wreck - sym.keys())
    if not wrlost:
        f = open(thin, "rb"); full = lambda part: next(k for k in wreck | far | seek if part in k)
        for n, size, want in (("31GenerateSystemDataFromDiscovery", 0xC4, [0x91400000 | 0x523 << 10 | 8 << 5 | 8, 0x91000000 | 0x740 << 10 | 8 << 5]),
                              ("16GenerateLocators", 0xBF8, [0xB9400000 | 0x504 // 4 << 10 | 20 << 5 | 1, 0xF9000000 | 0x510 // 8 << 10 | 20 << 5 | 8, 0xB9400000 | 0x2544 // 4 << 10 | 8 << 5 | 9, 0xB9400000 | 0x6B4 // 4 << 10 | 20 << 5 | 9, 0xF9400000 | 0x6B8 // 8 << 10 | 20 << 5 | 8]),
                              ("15GenerateInfomap", 0x44, [0xB9000000 | 0x510 // 4 << 10 | 9]), ("SolarSystemGenerator8Generate", 0x1500, [0xF9000000 | 0x2490 // 8 << 10 | 9 << 5 | 8, 0xB9400000 | 0x2548 // 4 << 10 | 8 << 5 | 10]),
                              ("19GenerateInhabitants", 0xAC, [0xB9400000 | 0x2534 // 4 << 10 | 8 << 5 | 8]), ("PlanetGenerator14GenerateBasics", 0x4EC, [0xB9000000 | 0x3528 // 4 << 10 | 19 << 5 | 28])):
            f.seek(sym[full(n)]); w = array.array("I", f.read(size)); wrlost += [f"{n} 的指令 {v:08X}" for v in want if v not in w]
        f.close()
    slost = sorted(seek - sym.keys())
    if not slost:
        f = open(thin, "rb")
        st = lambda reg, base, at: 0xB9000000 | at // 4 << 10 | base << 5 | reg
        G = "_ZN18cGcPlanetGenerator"
        for n, size, want in ((G + "14GenerateBasicsER13cGcPlanetDataiRKmb", 0x4EC, (st(8, 19, 0x3540),)),
                              (G + "15GenerateWeatherER13cGcPlanetDataim", 0x504, (st(8, 20, 0x1E40), st(10, 20, 0x1E48))),
                              (G + "11GenerateSkyER13cGcPlanetData", 0x178, (st(15, 1, 0x1E34), 0xF9400000 | 0x518 // 8 << 10 | 8)),
                              (G + "13GenerateWaterER13cGcPlanetDatab", 0x2D0, (st(16, 19, 0x351C),)),
                              (G + "8ReseedToER13cGcPlanetData15eGenerationSeed", 0xD0, (0xB9400000 | 0x3220 // 4 << 10 | 1 << 5 | 10, st(8, 0, 0xBA4))),
                              (G + "12GenerateInfoER13cGcPlanetData", 0x808, (0x91000000 | 0xBA4 << 10 | 19 << 5 | 2,)),
                              ("_ZN27cGcGalaxyAttributeGenerator13ClassifyVoxelERK26cGcGalacticVoxelCoordinateR28cGcGalaxyVoxelAttributesData", 0x250, (0xFD000000 | 0x78 // 8 << 10 | 19 << 5,))):
            f.seek(sym[n]); w = array.array("I", f.read(size)); slost += [f"{n} 的指令 {v:08X}" for v in want if v not in w]
        f.close()
    if missing: sys.exit("不兼容，找不到：" + "、".join(sorted(missing)))
    f = open(thin, "rb")
    def words(n, size): f.seek(sym[n]); return array.array("I", f.read(size))
    upd, full = words("_ZN12cGcGameState6UpdateEf", 0x700), words("_ZN14cGcPlayerState15IsInventoryFullE16eInventoryChoice", 40)
    add = words("_ZN17cGcInventoryStore3AddERK19cGcInventoryElement", 0x2D4)
    setw = words("_ZN18cGcPlayerInventory19SetInventoryElementERK18cGcInventoryHandleRK19cGcInventoryElement", 0x164)
    page = words("_ZNK18cGcFrontendManager28IsInventoryPageValidToAccessE13eFrontendPage", 0xA4)
    subi = words("_ZNK14cGcPlayerState36GetCurrentInventorySubIndexForChoiceE16eInventoryChoice", 0x64)
    give = words("_ZN17cGcInventoryStore17GiveSlotTechBonusERK17cGcInventoryIndex", 0xA8)
    most = words("_ZNK17cGcInventoryStore14GetMaxCapacityE16eInventoryChoice10eShipClass", 0xDC)
    make = words("_ZN17cGcInventoryStore17CreateTechElementERK13cGcTechnologyi", 0xAC)
    hold = words("_ZN17cGcInventoryStore27CanInventoryStoreTechnologyE16eInventoryChoiceRK13cGcTechnology10eShipClass", 0x20)
    fix = words("_ZN14cGcPlayerState16RepairTechnologyE16eInventoryChoiceRK17cGcInventoryIndexbbb", 0x544)
    stat = words("_ZN24cGcFrontendPageFunctions17DoTechStatSectionEPK13cGcTechnologyP12cGcNGuiLayer15eItemPopupLayer17cGcInventoryIndexPK17cGcInventoryStore", 0x6A0)
    steam = words("_ZN19cTkUserServiceSteam6UpdateEf", 0x800)
    f.close()
    base = sym["_ZN12cGcGameState6UpdateEf"]
    rel = lambda w: ((w & 0x3FFFFFF) ^ 0x2000000) - 0x2000000
    player = None
    for i, w in enumerate(upd):
        if w >> 26 == 0x25 and base + 4 * (i + rel(w)) == sym["_ZN14cGcPlayerState6UpdateEf"]:
            player = next((v >> 5 & 0xFFFF for v in reversed(upd[max(0, i - 4):i]) if v & 0xFFE0001F == 0x52800008), None)
            break
    inv = next((w >> 10 & 0xFFF for w in full if w & 0xFFC003FF == 0x91000000), None)
    shape = {"宽": 0x79C00000 | 0x40 << 10 | 19 << 5 | 9, "高": 0x79C00000 | 0x41 << 10 | 19 << 5 | 10,
             "物品个数": 0xB9400000 | 0x23 << 10 | 19 << 5 | 8, "物品列表": 0xF9400000 | 0x12 << 10 | 19 << 5 | 9}
    lost = [k for k, v in shape.items() if v not in add] + ([] if 0x91000000 | 0x30 << 10 | 23 << 5 | 23 in setw else ["单件大小"])
    def pair(w):
        return next(((a >> 10 & 0xFFF) << 12 | b >> 10 & 0xFFF for a, b in zip(w, w[1:]) if a & 0xFFC003FF == 0x91400008 and b & 0xFFC003FF == 0x91000100), None)
    tool, vehicle = pair(subi), pair(page)
    lost += [k for k, v in {"载具句柄": 0xB9400000 | 4 << 10 | 8, "场景位置": 0x91400000 | 0x258 << 10 | 8, "场景指针": 0xF9400000 | 0x7770 // 8 << 10 | 8 << 5 | 8}.items() if v not in page]
    lost += [k for k, v in {"增压列表": 0x91000000 | 0xC0 << 10 | 19 << 5, "增压类型": 0x52800000 | 4 << 5 | 8, "增压判断物品个数": 0xB9400000 | 0x23 << 10 | 19 << 5 | 8}.items() if v not in give]
    lost += [k for k, v in {"容量": 0x79C00000 | 0x42 << 10 | 19 << 5 | 8, "等级": 0xB9800000 | 0x40 << 10 | 19 << 5 | 9}.items() if v not in most]
    lost += ([] if 0x39400000 | 0x2C6 << 10 | 20 << 5 | 9 in make else ["充能开关"]) + ([] if 0xB9000000 | 7 << 10 | 31 in fix else ["损坏程度"]) + ([] if 0xB9800000 | 0x65 << 10 | 1 << 5 | 21 in hold else ["科技类别"])
    lost += [k for k, v in {"属性名称表": 0x52800000 | 209 << 5 | 9, "属性基准": 0xB9400000 | 0x63 << 10 | 20 << 5 | 2, "属性标记": 0x39400000 | 0x2CF << 10 | 20 << 5 | 3}.items() if v not in stat]
    for k, n, o in (("货币", "10AwardUnits", 0x894), ("纳米星团", "12AwardNanites", 0x898), ("水银", "13AwardSpecials", 0x89C)):
        f = open(thin, "rb"); lost += [] if 0xB9400000 | o // 4 << 10 | 8 in words(f"_ZN14cGcPlayerState{n}Ei", 0x2C) else [k]; f.close()
    f = open(thin, "rb"); lost += [] if 0xF9400000 | 2 << 10 | 8 in words("_ZNK14cGcApplication24IsSimulationShuttingDownEv", 0x10) else ["程序状态"]; f.close()
    stubs = subprocess.run(["otool", "-Iv", thin], capture_output=True, text=True).stdout
    stub = {int(l.split()[0], 16) - 0x100000000 for l in stubs.splitlines() if l.startswith("0x") and l.endswith("_SteamAPI_RunCallbacks")}
    sb = sym["_ZN19cTkUserServiceSteam6UpdateEf"]
    end = (sorted(every)[bisect.bisect_right(sorted(every), sb)] - sb) // 4
    calls = [hex(4 * i) for i, w in enumerate(steam[:end]) if w >> 26 == 0x25 and sb + 4 * (i + rel(w)) in stub]
print("玩家偏移", player and hex(player), "背包偏移", inv and hex(inv), "多用途工具偏移", tool and hex(tool), "载具偏移", vehicle and hex(vehicle), "缺失结构", lost, "每帧调用点", calls)
good = None not in (player, inv, tool, vehicle) and not lost and calls
print("兼容" if good else "不兼容，需要重新适配")
print("中文输入（命名框）：" + ("兼容" if not tlost else "不兼容，会自动停用这一项：" + "、".join(tlost)))
print("中文输入（聊天框）：" + ("兼容" if not tlost and not clost else "不兼容，会自动停用这一项：" + "、".join(clost or ["命名框那一项不兼容"])))
print("找热点：" + ("兼容" if not hlost else "不兼容，会自动停用这一项：" + "、".join(hlost)))
print("按符文查星球：" + ("兼容" if not hlost and not flost else "不兼容，会自动停用这一项：" + "、".join(flost or ["找热点那一项不兼容"])))
print("找行星：" + ("兼容" if not hlost and not flost and not slost else "不兼容，会自动停用这一项：" + "、".join(slost or ["按符文查星球那一项不兼容"])))
print("基地建造互通：" + ("兼容" if not blost else "不兼容，会自动停用这一项：" + "、".join(blost)))
print("放宽摆放判定：" + ("兼容" if not blost and not plost else "不兼容，会自动停用这一个开关：" + "、".join(plost or ["基地建造互通那一项不兼容"])))
print("货船菜单补分类：" + ("兼容" if not mlost else "不兼容，会自动停用这一项：" + "、".join(mlost)))
print("护卫舰部件上限：" + ("兼容" if not wlost else "不兼容，会自动停用这一项：" + "、".join(wlost)))
print("银河系名称：兼容" if gala <= sym.keys() else "银河系名称：取不到，面板只显示编号")
print("找拦截机：" + ("兼容" if not wrlost and not slost and not flost else "不兼容，会自动停用这一项：" + "、".join(wrlost + slost + flost)))
print("潜艇升降速度：" + ("兼容" if not dlost else "不兼容，会自动停用这一项：" + "、".join(dlost)))
sys.exit(not good)
