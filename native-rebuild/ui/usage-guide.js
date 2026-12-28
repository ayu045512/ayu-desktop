import {escapeHTML as h} from './dom.js';
import {localizeChinese} from './localization.js';

// Offline, read-only help. No component commands or network requests.
const groups=[
  {
    "title": [
      "01  快速上手与安装",
      "01  Getting started & installation"
    ],
    "items": [
      [
        "安装与覆盖升级",
        "Installation & updates",
        "首次安装请选择专用目录，确认最终安装路径。安装器缺少 WebView2 时尝试从微软官方下载并验证。覆盖升级选择原安装目录，保留自己的设置和数据。旧版组件启动且仍运行的游戏，首次升级前请保存并退出；新版组件启动的外部程序独立运行。",
        "Choose a dedicated destination and verify the final path. Setup attempts to download and verify Microsoft's official WebView2 runtime if missing. Upgrade in the existing installation directory to retain settings and data. Before upgrading from an affected old build, save and close games launched by its widgets; the new build launches external programs independently."
      ],
      [
        "打开和查找组件",
        "Enable and find components",
        "首页顶部切换「桌面组件」和「桌面增强」。搜索框可查找两类组件；卡片右下开关启停，左下「设置」直接进入配置，不会自动开启。",
        "Switch between Widgets and Customize on Home; Search finds both categories. Use the lower-right switch to enable or disable, and the lower-left Settings button to configure without enabling a widget."
      ],
      [
        "移动、缩放与锁定",
        "Move, resize & lock",
        "右键组件可打开设置、锁定位置、关闭或查看专用操作。解除锁定后拖动支持的普通区域移动，拖动可用边缘调整尺寸；游戏墙、展示卡等也可在设置中输入位置与尺寸。实际可用操作以组件菜单为准。",
        "Right-click a widget for Settings, position lock, close and component-specific commands. Unlock before dragging supported body areas or resizing edges. Game wall and cover cards also offer position and size fields. Available controls depend on the widget."
      ],
      [
        "更新提示与更新内容",
        "Update notification & release notes",
        "在设置 → 通用启用更新提醒；关于页可检查更新。发现新版本后下载并校验 SHA256，确认后才启动普通安装器。旧版升级后首次打开管理界面会显示「本次更新内容」，确认后同一版本不再重复弹出。",
        "Enable update reminders in Settings → General; check manually on About. Updates are downloaded and SHA256-verified before you confirm the installer. On an upgrade, the manager shows What's new once for the newly acknowledged release."
      ]
    ]
  },
  {
    "title": [
      "02  Dock、启动台与 Windows 任务栏",
      "02  Dock, Launchpad & Windows taskbar"
    ],
    "items": [
      [
        "三种任务栏模式",
        "Three taskbar modes",
        "桌面增强 → Dock 栏美化 → 设置 → 任务栏模式，选择智能切换模式、Windows 原生模式或大 Dock 模式。智能切换：桌面大 Dock，最大化普通窗口时 Windows 任务栏常驻；Windows 原生模式：使用原生任务栏且不召唤大 Dock；大 Dock 模式：大 Dock 留在桌面层，最大化时不显示任何任务栏。",
        "Customize → Dock → Taskbar mode offers Smart switching, Windows native mode and Large Dock mode. Smart switching uses Dock on the desktop and Windows taskbar for maximized ordinary windows. Native mode uses the Windows taskbar without Dock summoning. Large Dock mode keeps Dock behind apps and hides both bars during maximization."
      ],
      [
        "Win 键及全屏保护",
        "Win key & fullscreen protection",
        "全屏游戏或视频默认隐藏任务栏。按 Win 打开开始菜单时临时显示 Windows 任务栏，关闭后恢复隐藏。即使小窗口在全屏游戏前方、最大化软件在游戏后方，也按实际窗口层级判断；真正切到最大化普通软件时恢复常驻。截图覆盖层尽量维持原状态，独占全屏程序存在系统兼容性限制。",
        "True fullscreen normally hides the taskbar. Win opens Start and temporarily reveals the Windows taskbar; dismissing Start restores hiding. Small windows over a fullscreen game do not reveal the bar simply because a maximized app is behind the game. Switching to a maximized ordinary app restores its native bar. Screenshot overlays preserve the prior state where possible; exclusive fullscreen depends on Windows."
      ],
      [
        "锁定/解锁 Windows 任务栏",
        "Lock/unlock Windows taskbar",
        "首页搜索框右侧的增强设置提供 Windows 任务栏锁定/解锁，默认 Ctrl + Alt + T，可重新录入。解锁暂时使用系统任务栏；锁定恢复选定模式。它与 Dock 唤出是不同快捷键。",
        "Advanced settings beside Home Search manages native taskbar lock/unlock (Ctrl + Alt + T by default). Unlock temporarily uses Windows taskbar; lock resumes your selected mode. This is separate from Dock summoning."
      ],
      [
        "主动唤出 Dock",
        "Summon Dock on demand",
        "Dock 设置中的「启用唤出」开启后，默认双击 Alt；点击快捷键框可录入新快捷键，也可直接点 Alt ×2 设为双击 Alt。智能切换模式下即使全屏也可主动尝试唤出 Dock，点击外部或再次使用快捷键结束临时唤出。原生 Windows 模式不召唤 Dock。",
        "Enable summon in Dock settings. The default is double-tap Alt; record another shortcut or select Alt ×2 directly. Smart switching allows intentional temporary Dock summoning in fullscreen where Windows permits it. Click outside or use the shortcut again to dismiss. Native Windows mode does not summon Dock."
      ],
      [
        "图标、窗口预览和启动台",
        "App icons, window previews & Launchpad",
        "单击常驻应用打开或切换窗口；单窗口处于前台时再次点击最小化，后台或最小化时恢复。有多个窗口时使用预览切换或关闭相应窗口；预览关闭不强制结束程序。火箭图标打开启动台，搜索应用，分组菜单新建、改名、删除，拖动标签排序。",
        "Click a pinned app to open or switch; click its foreground single window to minimize, or click again to restore. Use previews for multiple windows or to request a normal window close. The rocket opens Launchpad; search, manage groups via menus, and drag tabs to reorder."
      ],
      [
        "系统托盘与消息红点",
        "System tray & attention badges",
        "打开 Dock 托盘入口，按应用支持的左键、右键或双击操作。微信、QQ 关闭窗口驻留托盘时优先唤醒已有实例；各软件和版本的托盘接口可能不同。图标红点表示 Windows 或应用提醒，不代表精确未读数。",
        "Open the Dock tray and use each app's supported click, right-click or double-click. QQ and WeChat tray-only windows are restored through their supported paths when possible. A red dot signals app attention, not an exact unread-message count."
      ]
    ]
  },
  {
    "title": [
      "03  图标收纳与灵动收纳盒",
      "03  Icon organizer & dynamic storage box"
    ],
    "items": [
      [
        "选择收纳目录",
        "Choose an archive directory",
        "桌面组件 → 图标收纳 → 设置，选择专用本地收纳目录（可在 D 盘）。图标收纳可能移动真实文件，不只是快捷方式；先备份重要文件。切换目录不自动合并或删除旧文件。迁移后重新选择实际目录。",
        "Widgets → Icon organizer → Settings: select a dedicated folder on a local drive such as D:. Archiving may move real files, not just links; back up important data. Switching locations does not merge or delete the old files. Reconnect after moving an archive."
      ],
      [
        "大分组和子分类",
        "Groups & subgroups",
        "顶部大分组、下方子分组通过右键或菜单新建、重命名、删除；拖动标签排序。「全部」显示当前大分组中的项目。目录按照大分组/子分组组织，如 桌面/软件、桌面/游戏。",
        "Use the top-level and lower subgroup menus to create, rename or delete categories. Drag tabs to reorder. All shows items in the current top-level group. Folders follow the group/subgroup structure, e.g., Desktop/Software."
      ],
      [
        "自动收纳与手动整理",
        "Automatic collection & manual sorting",
        "启用「同步新图标」后，新建的个人桌面项目在确认文件名后自动归类并移动，重名尝试编号而非覆盖。关闭时，新项目留在桌面，可手动拖入或批量整理。关闭自动同步不会将以前已收纳的文件移回。",
        "With Collect new icons enabled, new personal desktop items are classified and moved after naming; duplicate filenames are numbered if possible. With it off, new items stay on the desktop for manual or bulk collection. Changing the switch does not restore older archived files."
      ],
      [
        "刷新、重新收纳与还原",
        "Refresh, reorganize & restore",
        "刷新收纳只读取目录变化，不移动文件；重新收纳重新整理分类。整理到分类文件夹和还原到桌面前先核对预览。拖回桌面空白处恢复已归档项目，自动收纳开着时也保留主动移出的项目，直到手动重新收纳。同名目标不覆盖；检查提示中的失败或跳过项。",
        "Refresh rereads folder changes without moving files; Reorganize sorts them again. Review previews before bulk sorting or restoration. Drag archived items to blank desktop space to restore them; explicitly returned items remain there until manually collected even with automatic collection on. Existing names are not overwritten; review skipped or failed items."
      ],
      [
        "删除、实际位置和备份",
        "Deletion, real paths & backups",
        "移除图标不等于删除源文件；仅从收纳移除保留原文件，删除源文件须另行确认并核对路径。迁移前备份整个收纳目录，包括隐藏的 .ayu-history；手工移动可能影响还原记录。正在占用、权限不足或重名的文件不要强行覆盖。",
        "Removing an icon is not the same as deleting its source. Removing a reference preserves the file; deleting a source requires separate confirmation and path verification. Back up the entire archive including hidden .ayu-history before migration; manual moves may invalidate restoration records. Never force overwrite locked or conflicting files."
      ],
      [
        "灵动收纳盒：映射与快捷入口",
        "Dynamic storage box: links & mapped folders",
        "这是独立组件，不等同于图标收纳。设置中可命名、映射文件夹、添加本地文件/应用/文件夹、刷新、解除映射、排序。映射目录内容同步显示，解除映射和移除项目只移除引用，不删除原文件。",
        "This is separate from the icon organizer. Rename it, map a folder, add local files/apps/folders, refresh, unlink and reorder. Mapped contents sync to the box; unlinking or removing entries only removes references, never source files."
      ],
      [
        "收纳盒显示方式",
        "Storage box layouts",
        "支持网格、列表、文件夹快览。单击桌面快览展开，移开鼠标仍保持打开；单击桌面空白或切换其他窗口收回。展开后单击选中、双击打开原文件。",
        "Choose grid, list or folder preview. Click the preview to expand; moving the pointer away keeps it open. Click empty desktop space or switch windows to retract. Click to select and double-click to open an original item."
      ]
    ]
  },
  {
    "title": [
      "04  游戏墙、展示卡与封面",
      "04  Game wall, cover cards & artwork"
    ],
    "items": [
      [
        "导入非 Steam 或 Steam 游戏",
        "Import Steam and non-Steam games",
        "游戏墙 → 设置 → 本地游戏 → 选择游戏文件夹，可一次选择单个安装目录或游戏集合目录自动识别启动程序与封面；识别不确定的跳过，不自动运行程序。找不到时手动添加启动程序。Steam 来源可自动检测或手动添加多个游戏库并刷新。",
        "Game wall → Settings → Local games → Import game folder detects launchers and covers in a game directory or library collection. Ambiguous programs are skipped and never run automatically. Add a launcher manually if needed; Steam libraries can be auto-detected or mapped and refreshed."
      ],
      [
        "游戏墙操作与管理",
        "Game wall controls & management",
        "单击海报启动游戏，滚轮浏览；左键拖动海报移动整个组件，Alt + 左键拖动调整海报顺序。设置的「显示和排序」可拖动、上移/下移、修改本地游戏名称，隐藏或恢复。隐藏、移除引用或解除Steam映射不卸载游戏。边缘调整大小前先解除位置锁定。",
        "Click a poster to launch; scroll to browse. Drag a poster to move the widget; Alt+drag reorders posters. Visibility and order settings support reorder, hide, restore and local-game aliases. Hiding, removing references or unlinking Steam folders never uninstalls games. Unlock before resizing."
      ],
      [
        "多个独立游戏展示卡",
        "Independent game cover cards",
        "游戏展示卡 → 设置 → 展示卡管理 → 添加展示卡（最多16张）。选择要编辑的卡，选择游戏文件夹、手动选择启动程序或从 Steam 列表选择。每张卡的游戏、位置、尺寸、横竖版和材质独立；双击封面启动。关闭保留设置，删除仅移除对应卡片配置，不删游戏或图片。",
        "Game cover card → Settings → Game cards → Add game card (up to 16). Edit a card and choose a game folder, manual launcher or Steam entry. Each card keeps its own game, geometry, orientation and material. Double-click its cover to launch. Closing preserves settings; deleting a card never deletes games or images."
      ],
      [
        "自动封面和本地图片",
        "Automatic and local artwork",
        "封面设置优先使用自定义图，其次搜索本地游戏目录图片，再尝试匹配 Steam 本地海报。找不到时选择自己的横版或竖版图片；展示卡可拖动边缘改变大小。恢复自动封面只清除自定义引用，不删除原图。右键可打开已识别的游戏安装目录。",
        "Custom artwork takes priority, followed by local game-folder artwork and matching Steam cached posters. Select your own landscape or portrait image if needed; resize cover cards using their edges. Restore automatic artwork removes the custom reference, never original images. Right-click to open an identified game folder."
      ],
      [
        "联网查找与更换海报",
        "Online cover search & replacement",
        "右键游戏或在展示卡封面设置选择联网查找/更换封面。输入中英文游戏名并按回车；按全部/Steam/GOG 和横版/竖版筛选。候选区独立滚动，左侧缩略图和预览海报可查看效果；点击「使用该海报」才下载写入对应游戏目录，不覆盖原文件。",
        "Right-click a game or choose online cover search in the card's Cover section. Enter its Chinese or English name and press Enter; filter All/Steam/GOG and landscape/portrait. Scroll the independent candidate list; inspect thumbnails and Preview. Only Use this poster writes artwork to the game folder without overwriting originals."
      ],
      [
        "下载到下载文件夹的中转流程",
        "Protected game-folder fallback",
        "游戏目录写入失败时，按提示选择保存到下载文件夹，成功后自动打开位置。点击打开游戏文件夹，将指定海报手动移入，再点「已放入，加载封面」。未确认、写入失败或文件不匹配时保留旧封面。不会自动提权或改变游戏目录权限。",
        "If the game folder cannot be written, choose Save to Downloads and the location opens after download. Open the game folder, manually move the named poster, and click Load moved poster. Missing, mismatched or unconfirmed files leave current artwork unchanged; no permission changes or automatic elevation."
      ],
      [
        "独立游戏进程",
        "Independent game processes",
        "新版本中，从游戏墙、展示卡及组件启动的外部应用不再因退出或更新阿虞桌面被连带结束。升级自早期受影响版本时，首次覆盖安装前先退出由旧版组件启动的游戏并保存进度。",
        "External apps started by the updated widgets are no longer terminated when Ayu Desktop exits or updates. Before the first upgrade from an affected older build, save and close games launched by its widgets."
      ]
    ]
  },
  {
    "title": [
      "05  桌面组件与快捷操作",
      "05  Desktop widgets & shortcut controls"
    ],
    "items": [
      [
        "环形应用选择器",
        "Ring app selector",
        "设置中按编号为槽位添加、替换或移除本地应用；可拖动槽位或上下移动排序。桌面上滚轮或拖动环形区域旋转，编号帮助辨认顺序，双击同一应用图标启动。移动环形容器请从可拖动区域操作。",
        "Assign, replace or remove local apps in numbered slots; reorder via drag or move buttons. Scroll or drag the ring to rotate, use the ordinals for orientation, and double-click an app icon to launch. Move the container from its draggable area."
      ],
      [
        "系统快捷组件",
        "System shortcuts",
        "设置选择单项、双项或三项样式，每个槽位分别选择功能并可排序。双击普通系统项打开对应设置；按住普通区域拖动移动组件。回收站打开/清空等明确按钮仍单击，音量滑块直接拖动。位置锁定禁止移动和缩放。",
        "Choose the one-, two- or three-function style, select functions per slot and reorder. Double-click ordinary system items to open settings; drag ordinary areas to move. Explicit recycle-bin actions remain single-click, and the volume slider stays draggable. Position lock forbids moving/resizing."
      ],
      [
        "时间、日历、天气与黄历",
        "Clock, calendar, weather & almanac",
        "时间可选择三种样式，按需要调整材质、缩放与位置；日历显示月份并高亮今天；天气需要网络，可手动选择城市；黄历显示农历和每日宜忌。分别到对应组件设置调整。",
        "Choose clock style, material, scale and position; Calendar highlights today in its monthly view; Weather needs internet and supports manual location selection; Almanac shows the lunar date and daily guidance. Configure each widget separately."
      ],
      [
        "待办清单、番茄钟与倒数日",
        "Tasks, tomato timer & countdown",
        "待办清单新建、勾选、编辑、删除今日待办；番茄钟设置专注、短休息和长休息时长；倒数日指定目标日期、标题和正数/倒数方向。",
        "Add, complete, edit and delete today's tasks. Set focus, short-break and long-break durations in the tomato timer. Choose a target date, title and counting direction in Countdown."
      ],
      [
        "性能、桌面音乐和音频频谱",
        "Performance, desktop music & audio spectrum",
        "性能展示 CPU、GPU、内存、网络；这些是系统整体数据，不等同于阿虞桌面单独占用。桌面音乐读取 Windows 系统媒体信息，播放、暂停和切歌需播放器支持。音频频谱随电脑声音变化，可选显示样式。",
        "Performance displays system-wide CPU, GPU, memory and network use, not this app alone. Desktop music uses Windows media controls when the player supports them. Audio spectrum follows the computer's audio output; choose its visual style."
      ],
      [
        "时光",
        "Moments",
        "选择自己的照片或视频，调整样式和轮播；多个媒体可轮流展示。移动或删除原文件后重新添加即可，不会自动从网络下载媒体。",
        "Add your own photos or videos and choose appearance and rotation. Multiple items can rotate. Re-add a file moved or deleted at its source; no media is automatically downloaded."
      ]
    ]
  },
  {
    "title": [
      "06  灵动岛与通知工具",
      "06  Dynamic Island & notification tools"
    ],
    "items": [
      [
        "布局、交互及全屏设置",
        "Layout, interaction & fullscreen",
        "灵动岛设置中选择形态、大小、显示器、位置锁定、悬停展开、全屏隐藏和动画选项；按支持的布局选择展开内容，例如音乐、日历、待办、时间、性能和倒数日。预览帮助比较样式。",
        "In Dynamic Island settings select shape, size, monitor, lock, hover expansion, fullscreen hiding and motion options. Choose supported expanded content such as music, calendar, tasks, clock, performance and countdown. Preview available styles."
      ],
      [
        "实时通知和提醒",
        "Live notifications & reminders",
        "在灵动岛的实时通知中按需开启喝水、久坐、睡眠、下班、天气和更新提醒，按可用项目设定时间或间隔。功能依赖岛已启用，天气提醒需要所选城市的最新天气。",
        "In Island Notifications enable water, stand, bedtime, end-of-work, weather and update reminders as needed. Configure the available intervals or times; the island must be enabled, and weather reminders need current data for your selected city."
      ],
      [
        "QQ 与微信提醒",
        "QQ & WeChat alerts",
        "实时通知中独立开启 QQ 或微信提醒。QQ 可接收 Windows 通知或应用注意提示，微信只提示应用有新提醒，不读取聊天正文。消息摘要默认关闭，只在支持内容预览的通知上生效。",
        "Enable QQ and WeChat separately in Notifications. QQ uses Windows notifications or attention signals; WeChat signals app attention without reading chat content. Message previews default to off and only work when notification content supports them."
      ],
      [
        "剪切板历史与文件暂存",
        "Clipboard history & file stash",
        "灵动岛 → 工具，可独立启用剪切板历史并调节容量，查看、拷贝或移除历史记录；文件暂存单独开关，查看暂存数量。请勿对密码、验证码等敏感内容开启不需要的历史记录。",
        "Island → Tools independently enables clipboard history and sets capacity; view, copy or remove entries. File stash has its own switch and count. Avoid capturing passwords, codes or other sensitive clipboard content unnecessarily."
      ]
    ]
  },
  {
    "title": [
      "07  外观、动效、组件层级与多屏",
      "07  Appearance, motion, stacking & displays"
    ],
    "items": [
      [
        "组件材质及全局材质主题",
        "Widget materials & global themes",
        "各组件在设置中调整支持的材质、透明度、圆角和大小；桌面增强 → 全局材质主题可统一预设与独立选中描边。液态玻璃、磨砂玻璃和亚克力直接透出桌面，纹理柔化不等于读取壁纸。组件外观不一致时先检查全局与独立设置。",
        "Adjust supported material, opacity, corner radius and size per widget. Customize → Global material themes offers shared presets and selection outlines. Liquid, frosted and acrylic material reveals the current desktop; texture softness does not sample wallpaper. Check both global and individual settings."
      ],
      [
        "悬停动效与闲置占用",
        "Hover motion & idle resource use",
        "各组件设置中可独立调整整体缩放、图标动效（适用时）和过渡时长；缩放为 0% 关闭相应放大，100% 为原幅度。拖动滑块预览并松手保存。关闭或降低动效可减少交互时的渲染工作，静态画面仍显示，不需要持续渲染动效。",
        "Supported widgets have independent whole-widget and icon scaling and transition duration. 0% disables the scaling; 100% is the original amplitude. Preview while dragging and save on release. Reducing motion can lower rendering work during interaction; static widgets remain visible."
      ],
      [
        "调整层级及多屏位置",
        "Relative widget layering & displays",
        "普通支持的组件右键 → 调整层级 → 上移一层、下移一层、置于组件最上层或最下层。保存的是组件之间的相对顺序，不会把它们提升到普通程序窗口前方。特殊系统层级保留原规则；不支持的组件不显示该操作。支持显示器选择或跨屏拖动的组件可在相应设置/解锁后调整，混合 DPI 请检查位置。",
        "For supported widgets, right-click → Layer order → move one level up/down or place at the top/bottom among widgets. The relative order is saved and does not place them above ordinary apps. Special OS layers retain their policy. For widgets with display selection or cross-screen dragging, use Settings or unlocked movement; check position at mixed DPI."
      ],
      [
        "打开所在文件夹",
        "Open containing folder",
        "支持的应用、文件和游戏图标可右键打开所在文件夹；对 Steam 游戏打开安装目录，而不是海报缓存。该操作不移动、删除文件。",
        "Right-click a supported app, file or game icon to open its containing folder; Steam games use the installation directory, not the artwork cache. This never moves or deletes files."
      ],
      [
        "任务栏美化与图标隐藏",
        "Taskbar appearance & icon hiding",
        "任务栏美化控制原生 Windows 任务栏透明效果，与 Dock 切换规则独立。图标隐藏支持双击桌面隐藏/显示图标，可配置自动隐藏和输入恢复。图标隐藏只改变可见性，不等于移动或删除文件。",
        "Taskbar appearance changes the native taskbar's transparency independently of Dock switching. Icon hiding supports desktop double-click and configurable automatic hiding/input restoration. Hiding icons changes visibility, not file location or content."
      ]
    ]
  },
  {
    "title": [
      "08  通用设置、故障排查与数据保护",
      "08  Settings, troubleshooting & data protection"
    ],
    "items": [
      [
        "通用设置",
        "General preferences",
        "设置 → 通用可选择语言、开机启动、界面缩放、更新提醒和用户数据目录等可用设置。改变数据目录后按提示完全退出并重启。用户数据目录保存设置，收纳目录保存真实收纳内容；两者不是一回事。",
        "Settings → General offers available language, startup, interface scale, update reminders and user-data directory preferences. Quit fully and restart when changing data location. User data stores preferences; the archive directory stores collected contents."
      ],
      [
        "检查更新与回退",
        "Check updates & rollback",
        "设置 → 关于可检查更新、打开官方下载及回退上一版本。手动更新下载后会校验 SHA256，确认才启动安装器；自动更新失败可手动到 GitHub 下载。回退确认后恢复经过校验的最近程序备份，保留最新个人数据；没有可用备份或文件被改动时会拒绝执行。",
        "Settings → About offers manual checking, official downloads and rollback. In-app downloads verify SHA256 and require confirmation before installation; if automatic updates fail, use GitHub. A confirmed rollback restores the verified prior program backup and retains latest personal data; unavailable or tampered backups are refused."
      ],
      [
        "常见故障",
        "Troubleshooting",
        "组件不见：检查开关、位置锁、显示器和全屏状态。Dock 不见：检查原生模式、锁定/解锁和唤出开关。任务栏透明异常：正常退出其他任务栏美化工具对照。游戏无法打开：检查启动路径；封面找不到：重新选择目录或封面。收纳文件看不到：检查实际收纳目录、自动同步与图标隐藏。设置无法打开：检查 WebView2。",
        "Missing widget: check switch, position, monitor and fullscreen state. Missing Dock: check native mode, lock/unlock and summon setting. Transparency: quit competing taskbar beautifiers normally. Games: verify launcher and artwork paths. Missing files: check actual archive, auto-collection and icon visibility. Settings failure: check WebView2."
      ],
      [
        "问题反馈及隐私",
        "Diagnostics & privacy",
        "设置 → 问题反馈可以查看启动自检、复制摘要或生成本地报告。即使是最小摘要也要人工检查、脱敏；不要公开上传完整报告。详细报告可能含私人路径和文件名，须自行审阅，仅通过可信私密渠道分享。",
        "Settings → Report a problem provides self-checks, diagnostic summary copying and local report generation. Review and redact even minimal summaries. Do not upload full reports publicly; review detailed reports with private paths/names and use trusted private channels only."
      ],
      [
        "安装包分享、卸载及备份",
        "Sharing, uninstall & backups",
        "分享原始 Setup.exe、对应源码和 SHA256 文件，不发自己的已安装目录、Data、收纳文件夹或备份。首次安装使用接收者自己的数据。卸载或清理前先备份并按需还原收纳；正常退出程序后从 Windows 应用列表卸载，保留个人数据与用户改动文件。",
        "Share the original Setup.exe, matching source and SHA256 file, never your installed directory, Data, archives or backups. Fresh installs use the recipient’s own data. Back up and restore archived files as needed; quit normally, then uninstall via Windows Apps. Personal data and user-modified files are preserved."
      ]
    ]
  }
];
export function usageGuideMarkup(language='zh-CN'){
  const english=language==='en';
  const tr=(zh,en)=>h(english?en:localizeChinese(zh,language));
  return `<div class="ayu-guide"><p class="application-settings__privacy">${tr('这是一份离线使用手册，按实际操作场景分组。展开各章节查看具体步骤。','This offline guide is grouped by task. Expand a section for detailed steps.')}</p>${groups.map((group,index)=>`<details class="application-settings__field ayu-guide-group" ${index===0?'open':''}><summary><span>${tr(...group.title)}</span><svg viewBox="0 0 16 16" width="16" height="16" aria-hidden="true"><path d="m5 6 3 3 3-3" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/></svg></summary><div class="ayu-guide-content">${group.items.map(item=>`<div><h3>${tr(item[0],item[1])}</h3><p>${tr(item[2],item[3])}</p></div>`).join('')}</div></details>`).join('')}</div>`;
}
