#!/usr/bin/env python3
"""Generates the Zombies front end's own pages (data/main/ui/zm_maps.menu, zm_lobby.menu).

    python3 tools/gen_zm_menus.py data/main/ui

The pages copy the retail map list's look (levels_zombie: frame, row bars, fonts) and show dvars that the bo1_zm_*
commands fill (src/ui/ui_zm_pages.cpp). Menu source notes: the precompiler joins adjacent string literals, so local
variable names in scripts stay unquoted (setLocalVarString ui_choicegroup "x"); an item that uses `exp material`
must be `type 2` and the type must come first in the itemDef.
"""
import os,sys
OUT=sys.argv[1]
HDR='''// Generated layout, edit freely: a mod folder (fs_game) can ship its own ui/%s to replace this page.
// Same frame, fonts and row style as the retail map list (levels_zombie). Rows and text come from dvars that the
// bo1_zm_* commands fill (src/ui/ui_zm_pages.cpp).
'''
def frame(title_exp):
    return f'''		itemDef
		{{
			style 10
			rect -294.415 -198.5 588.83 397 2 2
			background "menu_zombie_lobby_frame_outer_ingame"
			forecolor 1 1 1 1
			visible 1
			decoration
		}}
		itemDef
		{{
			style 3
			rect -284.415 -188.5 568.83 377 2 2
			background "menu_zom_lobby_blood_big01"
			forecolor 0.8 0 0 0.125
			visible 1
			decoration
		}}
		itemDef
		{{
			type 1
			rect -269.415 -186.5 200 20 2 2
			textfont 6
			textalign 4
			textscale 0.5
			forecolor 1 1 1 1
			exp text( {title_exp} )
			visible 1
			decoration
		}}
'''
def row(y, idx, group, name, label_exp, visible_exp, action, focus_extra='', h=17, w=200, x=-270, extra_items=''):
    vis = f'visible when( {visible_exp} )' if visible_exp else 'visible 1'
    hv = f'localvarint( "ui_highlight" ) == {idx} && localvarstring( "ui_choicegroup" ) == "{group}"'
    if visible_exp: hv += f' && {visible_exp}'
    return f'''		itemDef
		{{
			style 3
			rect {x} {y} {w} {h} 2 2
			background "white"
			forecolor 0 0 0 0.3
			{vis}
			decoration
		}}
		itemDef
		{{
			style 3
			rect {x} {y} {w} {h} 2 2
			background "white"
			forecolor 1 1 1 1
			visible when( {hv} )
			decoration
		}}
		itemDef
		{{
			name "{name}"
			type 3
			rect {x} {y} {w} {h} 2 2
			textfont 1
			textalign 8
			textalignx 18
			textscale 0.4
			forecolor 1 1 1 1
			exp text( {label_exp} )
			{vis}
			onFocus {{ play "uin_navigation_over"; setLocalVarInt ui_highlight {idx}; setLocalVarString ui_choicegroup "{group}"; {focus_extra} }}
			leaveFocus {{ setLocalVarInt ui_highlight 0; }}
			action {{ {action} }}
		}}
		itemDef
		{{
			type 1
			rect {x} {y} {w} {h} 2 2
			textfont 1
			textalign 8
			textalignx 18
			textscale 0.4
			forecolor 0 0 0 1
			exp text( {label_exp} )
			visible when( {hv} )
			decoration
		}}
{extra_items}'''
def info_panel(prefix):
    return f'''		itemDef
		{{
			type 1
			rect -20 -125 278.884 30 2 2
			textfont 6
			textalign 5
			textscale 0.5
			forecolor 1 1 1 1
			exp text( dvarString( "{prefix}_title" ) )
			visible 1
			decoration
		}}
		itemDef
		{{
			type 2
			style 3
			rect -20 -95 278.884 200 2 2
			forecolor 1 1 1 0.9
			exp material( dvarString( "{prefix}_preview" ) )
			visible 1
			decoration
		}}
		itemDef
		{{
			type 1
			rect -18 104 273.884 14 2 2
			textfont 1
			textalign 5
			textscale 0.25
			forecolor 0.85 0.25 0.15 1
			exp text( dvarString( "{prefix}_source" ) )
			visible 1
			decoration
		}}
		itemDef
		{{
			type 1
			rect -18 120 273.884 65 2 2
			textfont 1
			textalign 5
			textscale 0.275
			forecolor 1 1 1 1
			autowrapped
			exp text( dvarString( "{prefix}_desc" ) )
			visible 1
			decoration
		}}
'''
def back(action):
    return f'''		itemDef
		{{
			type 3
			style 1
			rect -270 166 80 18 2 2
			backcolor 1 1 1 0
			border 1
			bordersize 1
			bordercolor 1 1 1 0.5
			textfont 1
			textalign 9
			textscale 0.315
			forecolor 1 1 1 1
			text "@PLATFORM_BACK"
			visible 1
			mouseEnter {{ play "uin_navigation_over"; }}
			action {{ play "uin_navigation_over"; {action} }}
		}}
'''
# ---------------- zm_maps
ROWS=12
rows=''
for i in range(ROWS):
    y=-125+19*i
    rows+=row(y,i+1,'zmmaps',f'zm_map{i}',f'dvarString( "ui_zm_rowtitle{i}" )',f'dvarString( "ui_zm_rowtitle{i}" ) != ""',
        f'play "uin_navigation_click"; execnow "bo1_zm_pick {i}"; close self; open zm_lobby;',
        focus_extra=f'execnow "bo1_zm_focus {i}";')
# the shown category's name above the rows, and its empty-list note
extra=f"""		itemDef
		{{
			type 1
			rect -270 -150 200 18 2 2
			textfont 1
			textalign 4
			textalignx 4
			textscale 0.3
			forecolor 0.85 0.25 0.15 1
			exp text( dvarString( "ui_zm_catname" ) )
			visible 1
			decoration
		}}
		itemDef
		{{
			type 1
			rect -270 -125 200 60 2 2
			textfont 1
			textalign 4
			textalignx 4
			textscale 0.25
			forecolor 1 1 1 0.7
			autowrapped
			exp text( dvarString( "ui_zm_empty" ) )
			visible when( dvarString( "ui_zm_empty" ) != "" )
			decoration
		}}
"""
# category tabs: four buttons side by side under the rows (Black Ops II is category 3, shown third); the shown one keeps a red bar
def tab(x,idx,label):
    return f"""		itemDef
		{{
			style 3
			rect {x} 110 52 17 2 2
			background "white"
			forecolor 0.55 0.08 0.05 0.9
			visible when( dvarInt( "ui_zm_cat" ) == {idx} )
			decoration
		}}
"""+row(110,30+idx,'zmmaps',f'zm_tab{idx}',f'"{label}"','',f'play "uin_navigation_click"; execnow "bo1_zm_cat {idx}"; setfocus zm_map0;',
        w=52,x=x).replace('textalign 8\n			textalignx 18\n			textscale 0.4','textalign 9\n			textalignx 0\n			textscale 0.2')
tabs=tab(-270,0,'WORLD AT WAR')+tab(-216,1,'BLACK OPS')+tab(-162,3,'BLACK OPS II')+tab(-108,2,'CUSTOM')
more=row(132,40,'zmmaps','zm_more','dvarString( "ui_zm_page" )','dvarInt( "ui_zm_catpages" ) > 1',
    'play "uin_navigation_click"; execnow "bo1_zm_page"; setfocus zm_map0;').replace('textalign 8\n			textalignx 18\n			textscale 0.4','textalign 9\n			textalignx 0\n			textscale 0.3')
maps=HDR%'zm_maps.menu'+f"""{{
	menuDef
	{{
		name "zm_maps"
		rect 0 0 640 480 0 0
		focuscolor 1 1 1 1
		onOpen {{ setdvar ui_zombiemode 1; execnow "bo1_zm_maps"; setLocalVarInt ui_highlight 1; setLocalVarString ui_choicegroup "zmmaps"; setfocus zm_map0; play uin_navigation_menu_lg_open; }}
		onESC {{ play uin_navigation_menu_lg_close; close blackout_3d_tv; close self; }}
{frame('"SELECT MAP"')}{extra}{rows}{tabs}{more}{info_panel('ui_zm_sel')}{back('play uin_navigation_menu_lg_close; close blackout_3d_tv; close self;')}	}}
}}
"""
# ---------------- zm_lobby
lb=''
items=[
 ('zm_changemap','"CHANGE MAP"','play "uin_navigation_click"; close self; open zm_maps;'),
 ('zm_fov','"FIELD OF VIEW:  " + string( int( dvarFloat( "bo1_mod_fov" ) ) )','play "uin_navigation_click"; execnow "bo1_zm_fov 5";'),
 ('zm_settings','"SETTINGS"','play "uin_navigation_click"; open options_new_pc;'),
]
lb+=row(-125,1,'zmlobby','zm_start','"START GAME"','dvarInt( "ui_zm_lobby_playable" ) == 1',
    'play "uin_navigation_click"; execnow "bo1_zm_start"; exec "set arcademode_lives 2; set arcademode_combined_score 0"; close self; open dummy_menu; uiscript sendMenuNotify "startlevel 0";')
# a map this engine cannot load: the first row says so and does nothing
lb+=f"""		itemDef
		{{
			style 3
			rect -270 -125 200 17 2 2
			background "white"
			forecolor 0 0 0 0.3
			visible when( dvarInt( "ui_zm_lobby_playable" ) != 1 )
			decoration
		}}
		itemDef
		{{
			type 1
			rect -270 -125 200 17 2 2
			textfont 1
			textalign 8
			textalignx 18
			textscale 0.4
			forecolor 1 1 1 0.35
			text "CAN'T START THIS MAP"
			visible when( dvarInt( "ui_zm_lobby_playable" ) != 1 )
			decoration
		}}
"""
for i,(n,lab,act) in enumerate(items):
    lb+=row(-125+19*(i+1)+8, i+2,'zmlobby',n,lab,'',act, h=17)
lobby=HDR%'zm_lobby.menu'+f"""{{
	menuDef
	{{
		name "zm_lobby"
		rect 0 0 640 480 0 0
		focuscolor 1 1 1 1
		onOpen {{ setdvar ui_zombiemode 1; setLocalVarInt ui_highlight 1; setLocalVarString ui_choicegroup "zmlobby"; focusfirst; play uin_navigation_menu_lg_open; }}
		onESC {{ play uin_navigation_menu_lg_close; close self; open zm_maps; }}
{frame('"SOLO GAME"')}{lb}		itemDef
		{{
			type 1
			rect -270 0 200 60 2 2
			textfont 1
			textalign 4
			textalignx 4
			textscale 0.25
			forecolor 1 1 1 0.6
			autowrapped
			text "The field of view applies in the game. A custom map loads its own mod folder."
			visible 1
			decoration
		}}
{info_panel('ui_zm_lobby')}{back('play uin_navigation_menu_lg_close; close self; open zm_maps;')}	}}
}}
"""
for name,text in (('zm_maps.menu',maps),('zm_lobby.menu',lobby)):
    open(os.path.join(OUT,name),'w').write(text.replace('\n','\r\n') if False else text)
    print(name,len(text))
