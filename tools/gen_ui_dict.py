# 生成 OrionUO UI 字典种子（UTF-8 无 BOM，tab 分隔，CRLF）
entries = [
    ("Sound and Music", "声音与音乐"),
    ("These settings affect the sound and music you will hear while playing Ultima Online.",
     "这些设置影响你在游玩《网络创世纪》时听到的声音和音乐。"),
    ("Sound options", "声音选项"),
    ("Sound on/off", "声音 开/关"),
    ("On/off sound effects", "开启/关闭音效"),
    ("Sound volume", "声音音量"),
    ("Sound effects volume value", "音效音量值"),
    ("Music options", "音乐选项"),
    ("Music on/off", "音乐 开/关"),
    ("On/off music", "开启/关闭音乐"),
    ("Music volume", "音乐音量"),
    ("Music volume value", "音乐音量值"),
    ("Play combat music", "播放战斗音乐"),
    ("On/off combat music in war mode", "在战斗模式下开启/关闭战斗音乐"),
    ("Sound filters", "声音过滤器"),
    ("Play footstep sounds", "播放脚步声"),
    ("Fast on mount", "骑乘时加快"),
    ("On/off footstep sound effects", "开启/关闭脚步音效"),
    ("When riding at a gallop, the sounds of steps are fast", "骑马疾驰时，脚步声会加快"),
    ("Calculate footstep sounds by tile under character", "根据角色脚下地形计算脚步声"),
    ("Calculation of footstep sounds depending on the tiles under the character", "根据角色脚下的地形来计算脚步声"),
    ("Footsteps sound volume:", "脚步声音量："),
    ("My footsteps sound volume:", "我的脚步声音量："),
    ("Footsteps sound effects volume value", "脚步音效音量值"),
    ("My footsteps sound effects volume value", "我的脚步音效音量值"),
    ("Play sounds in background", "在后台播放声音"),
    ("On/off sound while game is in background", "游戏处于后台时开启/关闭声音"),
    ("Disable Bard music", "禁用吟游诗人音乐"),
    ("Disable crafting sounds", "禁用制作音效"),
    ("Disable Spirit speak", "禁用灵言术音效"),
    ("Disable pack sounds", "禁用背包音效"),
    ("Disable various animal sounds", "禁用各种动物音效"),
    ("Disable various monster sounds", "禁用各种怪物音效"),
    ("Stun sounds", "眩晕音效"),
    ("Share stun in party", "在队伍中共享眩晕"),
    ("Play sound when you are a stunned", "当被眩晕时播放音效"),
    ("Send messages in the party chat when you stun someone", "当你眩晕他人时在队伍聊天中发送消息"),
    ("Orion's configuration", "Orion 配置"),
]

path = r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\config\orion_ui.txt"
with open(path, "wb") as f:
    for src, dst in entries:
        line = f"{src}\t{dst}\r\n"
        f.write(line.encode("utf-8"))
print(f"WROTE {path}  entries={len(entries)}")
