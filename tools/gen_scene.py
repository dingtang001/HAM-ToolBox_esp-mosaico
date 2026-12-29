#!/usr/bin/env python3
"""Generate the HAM Toolbox 480x480 GSP scene."""

from __future__ import annotations

import json
from pathlib import Path


OUT = Path("components/app_ham/ui/main.json")
BG = "#08131B"
CARD = "#11232F"
CARD2 = "#162E3B"
DOCK = "#0D1C25"
LINE = "#294453"
TEXT = "#F2F7F8"
MUTED = "#8EA7B5"
AMBER = "#FFB454"
TEAL = "#51D6C4"
RED = "#FF7A6B"
PURPLE = "#B59CFF"
BLUE = "#66B8FF"
GREEN = "#8CDF77"

objects: list[dict] = []


def safe_text(value: str) -> str:
    return (value.replace("‹", "<").replace("›", ">")
            .replace("−", "-").replace("–", "-"))


def add(obj: dict) -> None:
    objects.append(obj)


def container(parent: str, name: str, x: int, y: int, w: int, h: int, bg: str,
              radius: int = 16, border: str | None = None, dynamic_color: bool = False) -> None:
    obj = {
        "type": "container", "parent_name": parent, "name": name,
        "x": x, "y": y, "w": w, "h": h, "bg_color": bg, "radius": radius,
    }
    if border:
        obj["border_color"] = border
        obj["border_width"] = 1
    if dynamic_color:
        obj["dynamic"] = ["bg_color"]
    add(obj)


def page(name: str, hidden: bool = True) -> None:
    add({
        "type": "container", "parent_name": "root", "name": name,
        "x": 0, "y": 0, "w": 480, "h": 480, "bind": name,
        "bind_target": "visible", "bg_color": BG, "hidden": hidden,
        "dynamic": ["x", "y"],
    })


def label(parent: str, name: str, x: int, y: int, w: int, h: int, text: str,
          size: int = 16, color: str = TEXT, align: str = "left",
          dynamic: bool = False, dynamic_color: bool = False, bg: str | None = None,
          radius: int = 0, overflow: str = "ellipsis", charset: str | None = None) -> None:
    obj = {
        "type": "label", "parent_name": parent, "name": name,
        "x": x, "y": y, "w": w, "h": h, "text": safe_text(text), "font_size": size,
        "fg_color": color, "text_align": align, "overflow": overflow,
    }
    if dynamic or dynamic_color:
        obj["dynamic"] = ([ "text" ] if dynamic else []) + ([ "color" ] if dynamic_color else [])
    if bg:
        obj["bg_color"] = bg
    if radius:
        obj["radius"] = radius
    if charset:
        obj["font_charset"] = charset
    add(obj)


def button(parent: str, name: str, x: int, y: int, w: int, h: int, text: str,
           callback: str, arg: int | None = None, size: int = 17,
           bg: str = CARD2, fg: str = TEXT, radius: int = 13,
           align: str = "center", dynamic: bool = False) -> None:
    event = {"event": "click", "action": "call", "callback": callback}
    if arg is not None:
        event["arg"] = arg
    obj = {
        "type": "button", "parent_name": parent, "name": name,
        "x": x, "y": y, "w": w, "h": h, "text": safe_text(text), "font_size": size,
        "bg_color": bg, "fg_color": fg, "radius": radius,
        "text_align": align, "events": [event],
    }
    if dynamic:
        obj["dynamic"] = ["text"]
    add(obj)


def header(pg: str, title: str) -> None:
    button(pg, f"{pg}_back", 20, 24, 72, 44, "‹ 返回", "back", size=16, bg=CARD2)
    label(pg, f"{pg}_title", 104, 26, 350, 42, title, 26, TEXT, "left", overflow="ellipsis")


# ---------------------------------------------------------------- Home
page("pg_home", hidden=False)
container("pg_home", "home_mark", 32, 28, 6, 26, AMBER, 3)
label("pg_home", "home_brand", 48, 26, 180, 30, "HAM DESK", 20)
label("pg_home", "home_board", 300, 30, 148, 24, "ESP-MOSAICO", 13, MUTED, "right")
label("pg_home", "home_wifi", 32, 70, 106, 28, "Wi-Fi 离线", 14, TEAL, "center",
      True, True, "#172D39", 14)
label("pg_home", "home_loc", 146, 70, 134, 28, "位置 · 配置", 14, AMBER, "center",
      True, True, "#172D39", 14)
label("pg_home", "home_place", 288, 73, 160, 24, "哈尔滨", 14, MUTED, "right", True)
label("pg_home", "home_clock", 32, 112, 416, 112, "14:28", 88, TEXT, "left", True,
      charset="0123456789:")
label("pg_home", "home_date", 36, 218, 416, 30, "12月30日  周三  ·  当地时间", 20, MUTED, "left", True)
container("pg_home", "home_weather_card", 32, 254, 416, 144, CARD, 24, LINE)
container("home_weather_card", "home_sun", 28, 24, 46, 46, AMBER, 23)
container("home_weather_card", "home_cloud_body", 35, 51, 70, 38, "#D6E4E8", 19)
container("home_weather_card", "home_cloud_head", 48, 35, 42, 42, "#D6E4E8", 21)
label("home_weather_card", "home_temp", 132, 16, 124, 72, "18°", 58, TEXT, "left", True,
      charset="0123456789-°.")
label("home_weather_card", "home_weather", 264, 26, 132, 36, "多云", 25, TEXT, "left", True)
label("home_weather_card", "home_detail", 255, 68, 154, 24, "体感 17° · 湿度 62%", 14, MUTED, "left", True)
label("home_weather_card", "home_wind", 132, 98, 272, 24, "东南风 2 级 · 气压 1016 hPa", 14, TEAL, "left", True)
container("pg_home", "dock_home", 32, 416, 416, 56, DOCK, 20, LINE)
button("dock_home", "home_nav_home", 12, 8, 180, 40, "主页", "nav_home", 0, 18, AMBER, BG, 16)
button("dock_home", "home_nav_menu", 224, 8, 180, 40, "菜单", "nav_menu", 0, 18, DOCK, MUTED, 16)

# ---------------------------------------------------------------- Menu
page("pg_menu")
container("pg_menu", "menu_mark", 32, 28, 6, 26, TEAL, 3)
label("pg_menu", "menu_brand", 48, 26, 160, 30, "MENU", 20)
label("pg_menu", "menu_count", 244, 32, 104, 22, "8 个工具", 13, MUTED, "right")
button("pg_menu", "gesture_prev", 354, 27, 40, 34, "‹", "gesture_prev", size=22, bg=CARD2)
button("pg_menu", "gesture_next", 400, 27, 40, 34, "›", "gesture_next", size=22, bg=CARD2)
label("pg_menu", "menu_title", 32, 66, 416, 44, "无线电工具箱", 32)
label("pg_menu", "menu_sub", 34, 110, 416, 24, "选择要打开的功能", 16, MUTED)
menu_cards = [
    ("menu_radio", 32, 140, "网络广播\n在线音频", "open_radio", AMBER),
    ("menu_settings", 248, 140, "设置\n位置·网络·音量", "open_settings", TEAL),
    ("menu_exam", 32, 205, "考试刷题\nA·B·C 题库", "open_exam", PURPLE),
    ("menu_shortwave", 248, 205, "短波传播\n昼夜传播", "open_shortwave", BLUE),
    ("menu_cw", 32, 270, "CW 收发\n编码·解码", "open_cw", RED),
    ("menu_sat", 248, 270, "卫星跟踪\n每日星历", "open_satellite", GREEN),
    ("menu_sstv", 32, 335, "SSTV\n接收·发射", "open_sstv", "#FF8FC7"),
    ("menu_fmo", 248, 335, "FMO 监控\n局域网状态", "open_fmo", "#7BD8FF"),
]
for name, x, y, text, callback, color in menu_cards:
    button("pg_menu", name, x, y, 200, 58, text, callback, size=14, bg=CARD, fg=color, radius=18, align="left")
container("pg_menu", "dock_menu", 32, 416, 416, 56, DOCK, 20, LINE)
button("dock_menu", "menu_nav_home", 12, 8, 180, 40, "主页", "nav_home", 0, 18, DOCK, MUTED, 16)
button("dock_menu", "menu_nav_menu", 224, 8, 180, 40, "菜单", "nav_menu", 0, 18, TEAL, BG, 16)

# ---------------------------------------------------------------- Radio
page("pg_radio")
header("pg_radio", "网络电台")
button("pg_radio", "radio_vol_down", 354, 24, 46, 44, "−", "vol_down", size=24, bg=CARD2)
button("pg_radio", "radio_vol_up", 406, 24, 46, 44, "+", "vol_up", size=24, bg=CARD2)
container("pg_radio", "radio_card", 24, 80, 432, 120, CARD, 22, LINE)
label("radio_card", "radio_name", 18, 12, 396, 34, "选择电台或输入 URL", 24, TEXT, "left", True)
label("radio_card", "radio_url", 18, 46, 396, 34, "支持 MP3 / AAC / M4A / WAV 音频流", 12, MUTED, "left", True)
label("radio_card", "radio_state", 18, 86, 300, 24, "未播放", 14, TEAL, "left", True, True)
label("radio_card", "radio_volume", 326, 86, 88, 24, "音量 65", 14, AMBER, "right", True)
button("pg_radio", "radio_preset0", 24, 212, 432, 44, "测试音频 · Espressif MP3", "radio_preset", 0, 16, CARD, TEXT)
button("pg_radio", "radio_preset1", 24, 262, 432, 44, "SoundHelix 示例电台 1", "radio_preset", 1, 16, CARD, TEXT)
button("pg_radio", "radio_preset2", 24, 312, 432, 44, "SoundHelix 示例电台 2", "radio_preset", 2, 16, CARD, TEXT)
button("pg_radio", "radio_edit", 24, 364, 258, 48, "自定义 URL…", "radio_edit", size=17, bg=CARD2)
button("pg_radio", "radio_toggle", 290, 364, 90, 48, "播放/暂停", "radio_toggle", size=15, bg=TEAL, fg=BG)
button("pg_radio", "radio_stop", 388, 364, 68, 48, "停止", "radio_stop", size=16, bg=RED, fg=BG)
label("pg_radio", "radio_hint", 24, 418, 432, 44,
      "设备通过 Wi-Fi 播放直链；自定义地址请以音频扩展名结尾。\n播放时请确认网络已连接且音量合适。",
      13, MUTED, "left", False, False, CARD, 12, "clip")

# -------------------------------------------------------------- Settings
page("pg_settings")
header("pg_settings", "设置")
label("pg_settings", "set_summary", 24, 78, 432, 26, "哈尔滨 · 45.80°N 126.53°E · 150m", 16, AMBER, "left", True)
container("pg_settings", "set_location_card", 20, 108, 440, 142, CARD, 20, LINE)
for idx, (name, text) in enumerate([("set_city0", "哈尔滨"), ("set_city1", "北京"),
                                    ("set_city2", "上海"), ("set_city3", "广州")]):
    button("set_location_card", name, 10 + idx * 106, 10, 100, 36, text, "set_city", idx, 14)
for idx, (name, text, cb) in enumerate([
    ("set_lat_down", "纬度 −0.5", "set_lat_down"), ("set_lat_up", "纬度 +0.5", "set_lat_up"),
    ("set_lon_down", "经度 −0.5", "set_lon_down"), ("set_lon_up", "经度 +0.5", "set_lon_up"),
]):
    button("set_location_card", name, 10 + idx * 106, 54, 100, 36, text, cb, size=13)
for idx, (name, text, cb) in enumerate([
    ("set_alt_down", "海拔 −50", "set_alt_down"), ("set_alt_up", "海拔 +50", "set_alt_up"),
    ("set_tz_down", "时区 −1", "set_tz_down"), ("set_tz_up", "时区 +1", "set_tz_up"),
]):
    button("set_location_card", name, 10 + idx * 106, 96, 100, 36, text, cb, size=13)
container("pg_settings", "set_audio_card", 20, 260, 440, 132, CARD, 20, LINE)
label("set_audio_card", "set_audio", 14, 8, 410, 24, "声音与 CW · 音量 65 · 音调 700Hz · 20WPM", 14, TEXT, "left", True)
audio_buttons = [
    ("set_vol_down", "音量 −", "vol_down"), ("set_vol_up", "音量 +", "vol_up"),
    ("set_tone_down", "音调 −", "tone_down"), ("set_tone_up", "音调 +", "tone_up"),
    ("set_wpm_down", "速度 −", "wpm_down"), ("set_wpm_up", "速度 +", "wpm_up"),
]
for idx, (name, text, cb) in enumerate(audio_buttons):
    button("set_audio_card", name, 10 + idx * 70, 40, 66, 36, text, cb, size=13)
label("set_audio_card", "set_nmea", 14, 88, 412, 30, "GPS：未启用串口 NMEA", 14, TEAL, "left", True)
label("pg_settings", "set_footer", 24, 404, 432, 48,
      "位置与参数即时保存。未收到 NMEA 定位时，\n太阳能传播、天气与卫星预测使用上方坐标。",
      13, MUTED, "left", False, False, CARD, 12)

# ---------------------------------------------------------------- Exam
page("pg_exam")
header("pg_exam", "考试刷题")
for idx, (name, text) in enumerate([("exam_tab_a", "A 类"), ("exam_tab_b", "B 类"), ("exam_tab_c", "C 类")]):
    button("pg_exam", name, 24 + idx * 146, 82, 140, 46, text, "exam_class", idx, 18, CARD, AMBER, dynamic=True)
container("pg_exam", "exam_stats_card", 24, 142, 432, 142, CARD, 20, LINE)
for idx, name in enumerate(["exam_count", "exam_best", "exam_accuracy", "exam_progress"]):
    label("exam_stats_card", name, 18, 12 + idx * 31, 396, 28, "—", 16, TEXT if idx < 2 else MUTED, "left", True)
button("pg_exam", "exam_start_seq", 24, 300, 432, 50, "开始顺序练习", "exam_start", 0, 19, AMBER, BG)
button("pg_exam", "exam_start_random", 24, 358, 432, 46, "随机练习", "exam_start", 1, 17, TEAL, BG)
button("pg_exam", "exam_reset", 24, 414, 432, 46, "重置本类进度", "exam_reset", size=16, bg=CARD2, fg=RED)

# ------------------------------------------------------------- Exam quiz
page("pg_exam_quiz")
button("pg_exam_quiz", "quiz_back", 18, 22, 70, 42, "‹ 返回", "back", size=15, bg=CARD2)
label("pg_exam_quiz", "quiz_title", 98, 24, 240, 36, "A 类练习", 22, TEXT, "left", True)
label("pg_exam_quiz", "quiz_progress", 332, 30, 128, 26, "1 / 683", 15, MUTED, "right", True)
label("pg_exam_quiz", "quiz_prompt", 24, 70, 432, 106, "正在载入题目…", 15, TEXT, "left", True, False, None, 0, "clip")
label("pg_exam_quiz", "quiz_feedback", 24, 176, 432, 24, "", 14, TEAL, "left", True, True)
for idx in range(4):
    button("pg_exam_quiz", f"quiz_opt{idx}", 20, 202 + idx * 52, 440, 46,
           f"{chr(65 + idx)}. —", "quiz_option", idx, 14, CARD, TEXT, dynamic=True, align="left")
button("pg_exam_quiz", "quiz_action", 120, 412, 240, 46, "提交答案", "quiz_action", size=18, bg=AMBER, fg=BG, dynamic=True)

# ----------------------------------------------------------- Shortwave
page("pg_shortwave")
header("pg_shortwave", "短波传播")
button("pg_shortwave", "sw_prev", 350, 24, 48, 44, "‹", "sw_page", 0, 24, CARD2)
button("pg_shortwave", "sw_next", 406, 24, 48, 44, "›", "sw_page", 1, 24, CARD2)
label("pg_shortwave", "sw_summary", 24, 78, 432, 26, "哈尔滨 · 当前太阳高度 — · 当地 14:28", 14, AMBER, "left", True)
for idx in range(5):
    button("pg_shortwave", f"sw_row{idx}", 24, 108 + idx * 43, 432, 38,
           f"波段 {idx + 1}", "sw_row", idx, 15, CARD, TEXT, dynamic=True, align="left")
label("pg_shortwave", "sw_detail", 24, 330, 432, 62, "选择波段查看传播说明", 14, TEXT, "left", True, False, CARD, 14, "clip")
for idx in range(24):
    container("pg_shortwave", f"sw_bar{idx}", 61 + idx * 15, 400, 13, 32, "#24394A", 3,
              dynamic_color=True)
label("pg_shortwave", "sw_hour00", 48, 436, 40, 18, "00", 11, MUTED, "center")
label("pg_shortwave", "sw_hour12", 218, 436, 40, 18, "12", 11, MUTED, "center")
label("pg_shortwave", "sw_hour24", 402, 436, 40, 18, "24", 11, MUTED, "center")
label("pg_shortwave", "sw_footer", 24, 454, 432, 18, "青绿 良好 · 琥珀 一般 · 深蓝 差", 11, MUTED, "center", True)

# ------------------------------------------------------------------- CW
page("pg_cw")
header("pg_cw", "CW 收发")
container("pg_cw", "cw_encode_card", 20, 78, 440, 146, CARD, 20, LINE)
label("cw_encode_card", "cw_encode_caption", 14, 8, 410, 24, "发报内容", 14, MUTED)
label("cw_encode_card", "cw_text", 14, 30, 412, 32, "CQ CQ DE BH1ABC", 20, TEXT, "left", True)
label("cw_encode_card", "cw_code", 14, 62, 412, 36, "—.—.  ——.—", 12, TEAL, "left", True)
button("cw_encode_card", "cw_edit", 10, 102, 126, 36, "编辑文字", "cw_edit", size=15)
button("cw_encode_card", "cw_play", 146, 102, 126, 36, "扬声器发报", "cw_play", size=15, bg=AMBER, fg=BG)
button("cw_encode_card", "cw_stop", 282, 102, 126, 36, "停止", "cw_stop", size=15, bg=RED, fg=BG)
container("pg_cw", "cw_decode_card", 20, 232, 440, 178, CARD, 20, LINE)
label("cw_decode_card", "cw_decode_caption", 14, 8, 410, 24, "麦克风实时解码", 14, MUTED)
label("cw_decode_card", "cw_listen_state", 14, 32, 412, 24, "未开始", 14, TEAL, "left", True, True)
label("cw_decode_card", "cw_decoded", 14, 60, 412, 64, "等待接收 CW 信号…", 15, TEXT, "left", True, False, CARD2, 12)
button("cw_decode_card", "cw_listen_btn", 10, 132, 154, 36, "开始收听", "cw_listen_toggle", size=15, bg=TEAL, fg=BG, dynamic=True)
button("cw_decode_card", "cw_clear", 174, 132, 94, 36, "清空", "cw_clear", size=15)
button("cw_decode_card", "cw_tone_down", 278, 132, 72, 36, "音调−", "tone_down", size=14)
button("cw_decode_card", "cw_tone_up", 358, 132, 72, 36, "音调+", "tone_up", size=14)
label("pg_cw", "cw_hint", 24, 418, 432, 44,
      "发报速度 20 WPM · 音调 700 Hz\n解码建议：麦克风靠近电台扬声器，30-35 WPM 以内。",
      13, MUTED, "left", True, False, CARD, 12, "clip")

# ------------------------------------------------------------- Satellite
page("pg_sat")
button("pg_sat", "sat_back", 16, 24, 66, 42, "‹ 返回", "back", size=15, bg=CARD2)
label("pg_sat", "sat_header", 90, 26, 156, 38, "卫星跟踪", 24)
button("pg_sat", "sat_prev", 250, 24, 40, 42, "‹", "sat_select", 0, 22, CARD2)
button("pg_sat", "sat_next", 294, 24, 40, 42, "›", "sat_select", 1, 22, CARD2)
button("pg_sat", "sat_search_open", 340, 24, 68, 42, "检索", "sat_search_open", size=14, bg=GREEN, fg=BG)
button("pg_sat", "sat_refresh", 414, 24, 50, 42, "更新", "sat_refresh", size=12, bg=TEAL, fg=BG)
label("pg_sat", "sat_name", 24, 74, 432, 30, "ISS (ZARYA)", 22, GREEN, "left", True)
add({
    "type": "image", "parent_name": "pg_sat", "name": "sat_sky",
    "x": 24, "y": 110, "w": 190, "h": 190, "image": "images/sat_sky.png",
    "codec": "store", "bind": "sat_sky",
})
label("pg_sat", "sat_azel", 226, 112, 230, 28, "方位 — · 仰角 —", 18, TEXT, "left", True)
label("pg_sat", "sat_state", 226, 144, 230, 26, "正在计算…", 16, TEAL, "left", True, True)
label("pg_sat", "sat_pass0", 226, 176, 230, 36, "读取下一次过境…", 13, TEXT, "left", True, False, None, 0, "clip")
label("pg_sat", "sat_pass1", 226, 212, 230, 36, "", 13, MUTED, "left", True, False, None, 0, "clip")
label("pg_sat", "sat_pass2", 226, 248, 230, 36, "", 13, MUTED, "left", True, False, None, 0, "clip")
label("pg_sat", "sat_time", 226, 286, 230, 22, "过境时间均为当地时间", 12, MUTED, "left", True)
container("pg_sat", "sat_info_card", 24, 314, 432, 104, CARD, 18, LINE)
label("sat_info_card", "sat_info", 14, 8, 404, 34, "FM · 下行 — · 上行 —", 14, TEAL, "left", True)
label("sat_info_card", "sat_ephem", 14, 44, 404, 22, "星历：内置快照", 12, MUTED, "left", True)
label("sat_info_card", "sat_location", 14, 70, 404, 22, "观测点：哈尔滨 45.80°N 126.53°E", 12, MUTED, "left", True)
label("pg_sat", "sat_footer", 24, 424, 432, 40,
      "简化 J2/开普勒模型：用于规划过境，精确跟踪请连接 NMEA。\n圆环：外圈地平线，上北下南，中心天顶。",
      12, MUTED, "left", False, False, CARD, 12, "clip")

# -------------------------------------------------------- Satellite search
page("pg_sat_search")
header("pg_sat_search", "卫星检索")
label("pg_sat_search", "sat_search_summary", 24, 78, 432, 24,
      "按名称或 NORAD 编号检索全部 active 卫星", 13, MUTED, "left", True)
button("pg_sat_search", "sat_search_edit", 20, 106, 440, 48,
       "输入名称或编号…", "sat_search_edit", size=16, bg=CARD, fg=AMBER, dynamic=True, align="left")
for idx in range(5):
    button("pg_sat_search", f"sat_search_row{idx}", 20, 164 + idx * 46,
           440, 40, "—", "sat_search_pick", idx, 14, CARD, TEXT, dynamic=True, align="left")
button("pg_sat_search", "sat_search_prev", 20, 400, 100, 38,
       "上一页", "sat_search_page", 0, 14, CARD2)
button("pg_sat_search", "sat_search_next", 130, 400, 100, 38,
       "下一页", "sat_search_page", 1, 14, CARD2)
label("pg_sat_search", "sat_search_page_label", 246, 407, 214, 24,
      "结果 0", 13, MUTED, "right", True)
label("pg_sat_search", "sat_search_hint", 20, 444, 440, 20,
      "点击结果加入自定义跟踪列表并返回", 12, MUTED, "center")

# --------------------------------------------------------------- SSTV
page("pg_sstv")
header("pg_sstv", "SSTV 收发")
label("pg_sstv", "sstv_status", 24, 78, 432, 26, "Robot36 · 等待操作", 15, AMBER, "left", True, True)
add({
    "type": "image", "parent_name": "pg_sstv", "name": "sstv_canvas",
    "x": 80, "y": 108, "w": 320, "h": 240, "image": "images/sstv_placeholder.png",
    "codec": "store", "bind": "sstv_canvas",
})
button("pg_sstv", "sstv_rx_toggle", 20, 358, 136, 46, "开始接收", "sstv_rx_toggle", size=16, bg=TEAL, fg=BG, dynamic=True)
button("pg_sstv", "sstv_tx", 164, 358, 136, 46, "发射图像", "sstv_tx", size=16, bg=AMBER, fg=BG)
button("pg_sstv", "sstv_stop", 308, 358, 152, 46, "停止", "sstv_stop", size=16, bg=RED, fg=BG)
label("pg_sstv", "sstv_info", 24, 414, 432, 48,
      "接收使用板载麦克风；发射使用最近一次完整接收图。\n没有接收图时发射内置 CQ 测试图案。",
      13, MUTED, "left", True, False, CARD, 12, "clip")

# ------------------------------------------------------------------ FMO
page("pg_fmo")
header("pg_fmo", "FMO 监控")
container("pg_fmo", "fmo_main_card", 20, 80, 440, 134, CARD, 20, LINE)
label("fmo_main_card", "fmo_host", 16, 10, 408, 22, "主机：未配置", 13, MUTED, "left", True)
label("fmo_main_card", "fmo_conn", 16, 34, 250, 24, "等待配置", 14, TEAL, "left", True, True)
label("fmo_main_card", "fmo_grid", 280, 34, 144, 24, "网格 —", 14, MUTED, "right", True)
label("fmo_main_card", "fmo_current", 16, 62, 250, 56, "无通联", 38, AMBER, "left", True)
label("fmo_main_card", "fmo_speaking", 270, 76, 154, 30, "空闲", 18, MUTED, "right", True, True)
container("pg_fmo", "fmo_stats_card", 20, 224, 440, 126, CARD, 20, LINE)
label("fmo_stats_card", "fmo_last", 16, 10, 408, 28, "上次呼号：—", 18, TEXT, "left", True)
label("fmo_stats_card", "fmo_station", 16, 44, 408, 26, "当前站点：—", 16, TEAL, "left", True)
label("fmo_stats_card", "fmo_qso", 16, 76, 408, 24, "QSO：— · 事件：0", 14, MUTED, "left", True)
label("fmo_stats_card", "fmo_endpoint", 16, 100, 408, 20, "协议：/events + /ws", 12, MUTED, "left", True)
button("pg_fmo", "fmo_edit_host", 20, 360, 170, 46, "编辑主机", "fmo_edit_host", size=16, bg=CARD2)
button("pg_fmo", "fmo_reconnect", 198, 360, 110, 46, "重连", "fmo_reconnect", size=16, bg=TEAL, fg=BG)
button("pg_fmo", "fmo_station_refresh", 316, 360, 144, 46, "刷新站点", "fmo_station_refresh", size=16, bg=CARD2)
label("pg_fmo", "fmo_hint", 24, 416, 432, 46,
      "兼容 54dashayu/esp32-fmo-companion 的 WebSocket 协议。\n在设置中填写同一局域网的 FMO 主机 IP 或域名。",
      13, MUTED, "left", True, False, CARD, 12, "clip")

# -------------------------------------------------------------- Keyboard
page("pg_keyboard")
button("pg_keyboard", "kb_back", 18, 22, 68, 42, "‹ 返回", "back", size=15, bg=CARD2)
label("pg_keyboard", "kb_title", 98, 24, 246, 36, "编辑 URL", 22, TEXT, "left", True)
label("pg_keyboard", "kb_charset", 344, 31, 118, 24, "小写", 14, AMBER, "right", True)
label("pg_keyboard", "kb_text", 20, 76, 440, 68, "", 16, TEXT, "left", True, False, CARD2, 14)
for idx in range(30):
    button("pg_keyboard", f"kb_key{idx}", 20 + (idx % 6) * 74, 156 + (idx // 6) * 47,
           69, 42, "", "kb_char", idx, 17, CARD, TEXT, dynamic=True)
for idx, name in enumerate(["小写", "大写", "数字", "符号"]):
    button("pg_keyboard", f"kb_set{idx}", 20 + idx * 112, 394, 104, 32, name,
           "kb_set", idx, 14, CARD2)
button("pg_keyboard", "kb_backspace", 20, 432, 130, 36, "退格", "kb_backspace", size=15, bg=CARD2)
button("pg_keyboard", "kb_clear", 156, 432, 100, 36, "清空", "kb_clear", size=15, bg=CARD2, fg=RED)
button("pg_keyboard", "kb_done", 262, 432, 198, 36, "完成", "kb_done", size=16, bg=TEAL, fg=BG)

# Root must be first so implicit page z-order stays above the background.
scene = {
    "screen": "ham_toolbox",
    "w": 480,
    "h": 480,
    "screen_bg": BG,
    "font": "fonts/NotoSansSC-Bold.otf",
    "default_font_size": 16,
    "swipe": False,
    "objects": [{
        "type": "container", "parent": -1, "name": "root",
        "x": 0, "y": 0, "w": 480, "h": 480, "bg_color": BG,
    }] + objects,
}
OUT.parent.mkdir(parents=True, exist_ok=True)
OUT.write_text(json.dumps(scene, ensure_ascii=False, indent=1) + "\n", encoding="utf-8", newline="\n")
print(f"wrote {OUT} with {len(scene['objects'])} objects")
