# 网易云音乐歌单管理（参照 App、贴近本地交互）设计

## 意图与原因

给现有网易云音乐（`docs/modules/netease.md`）补齐歌单操作：在设备上直接新建、管理、编辑、收藏/取消收藏网易云歌单，给歌单加歌、移出歌曲、手动调整曲序，而所有数据只走网易云 API 与现有网易云缓存，不写入本地 SQLite `playlist` 表、本地 Favorites、播放/听歌历史或首页固定。

操作范围以网易云音乐 App 实际具备的歌单功能为准，只做 App 有且设备能承载的；能够映射到本地 m1+music 歌单交互的，沿用本地 Playlists / Songs 页的控件、卡片、键盘、选择/编辑模式、picker 与提示文案，保持手感一致。

## 目标与非目标

目标：

- **新建歌单**：名称 + 公开/私密；入口在 Created Playlists 的动作卡，以及添加歌单 picker 顶部的 New Playlist 行（新建后直接把所选歌曲加入新歌单）。
- **编辑歌单信息**：名称、简介、标签、公开/私密；每项单独提交并即时生效。
- **删除与批量删除**：歌单页删除单个自有歌单；Created Playlists 的管理模式多选删除。
- **管理歌单（Created / Subscribed）**：Created Playlists 管理模式可多选删除并拖拽调整自有歌单顺序（仅列表视图、默认排序、列表已完整加载时）；Subscribed Playlists 管理模式可多选取消收藏（Uncollect）。
- **收藏 / 取消收藏歌单**：非自有歌单详情页提供 Collect / Uncollect（取消收藏先确认）；Subscribed Playlists 管理模式可批量取消收藏。
- **添加歌曲**：歌曲行菜单与现有选择模式 Add to Playlist 打开 picker（新增 New Playlist 行）；自有歌单编辑模式的 `+` 与空歌单的 Add Songs 行打开搜索加歌页，点歌直接加入并显示已加入标记。
- **移除歌曲**：自有歌单曲目行菜单 Remove from Playlist、选择模式 Remove 与编辑模式 Delete（批量确认）。
- **更改歌曲排序**：自有歌单手动拖拽 handle 调整曲序，以及 App 的按收藏时间（新→旧 / 旧→新）、按单曲名、按专辑名、按歌手名、无音源歌曲置底排序；所有实际改动都提交完整曲序并在写后读回确认，需要完整曲目快照。
- 所有新页面/控件按现有 NetEase 页栈与缓存规则工作，离线仍可浏览缓存，写入在无 Wi-Fi、guard、kill switch 下拒绝并提示。

非目标（明确排除）：

- **本地歌单专属功能**：Playlists 页的 Import/Export、Clean Up（缺失文件）、Pin Playlist / 首页固定、本地生成封面（`plcover`）、从本地媒体库添加歌曲、picker 的 Favorites 行。这些不是网易云 App 的歌单能力。
- **App 有但设备/协议不承载的项**：改封面（NOS 三步上传需要 multipart/直传第三方存储，且设备没有相册；worker 目前只支持网易云表单 POST）、分享/复制链接（M1+ 无分享目标与剪贴板入口）、评论/动态、云盘、视频歌单、一起听。
- **恢复歌单（回收站）**：安卓 App 的「恢复歌单」目前没有找到可验证的网易云 API 端点（仅 App 私有交互）；按「只走网易云 API」约束不实现，也不做本地替代，待确认可用端点后再补。
- 不新增设置项或持久化文件；不改 `VERSION`、`test/golden.sha256`、`docs/history.md`；不改本地 Playlists/Songs/Albums 页与本地库逻辑。
- 不做官方榜单、推荐、搜索等非自有歌单的编辑与删除；它们只能 Collect/Uncollect（若接口接受）或只读浏览。

## 约束

- **非本地硬约束**：本设计中表示状态的“本地”只指页面内存或网易云自己的缓存（`ne-lists`、`ne-art` 等），绝不读写 `/mnt/data/database.db`、本地 `playlists-*`/`playlists-meta`/`playlist-covers` 文件、本地 Favorites/myfav、pins、本地媒体库或本地视图/排序文件。网易云行的所有按钮与回调只调用 `ne_api_*`（即上表网易云接口）、网易云缓存与页面内存；禁止调用 `createPlayListItem`、`deletePlaylist`、`batch_delete_file`、`batch_add_file`、`deleteMusicFromPlaylist`、`so_remove_ids`、`so_reorder_rows`、`toolsUpdateDbTable`、`toolsInsertDbTable`、`sg_*`、`pl_*`、`picker_*`、`pins_*`、`plm_*`、`loadLocalClassList`、`stock_playlist_export`、本地 `playlist_page`/`songs_open_playlist`；不得把本地记录或 `REC_ID` 传给 rowmenu/选择/拖拽代码。复用的共享 UI 组件只提供几何、绘制与通用输入，回调全部接网易云实现。
- 请求只在 `patch/neapi.c` 的单个串行 worker 中发出，页面通过定时器取结果；worker 不调用 stock 函数或控件。
- 所有新字符串进 `tools/pod_i18n.py` 全部 13 种语言；新图标进 `tools/mod_icons.py`；不新增 hook 或固定地址 pin（如需新符号按 `tools/pod_pins.py` 规则单独验证）。
- 写操作不自动重试；同一页面同一时刻只允许一个待处理写请求；重复点击忽略。写请求失败保留旧状态并 toast `Try Again`（guard/auth/blocked 用现有映射文案）。写请求业务成功（业务码 200/返回有效 id）即视为服务端已接受，随后失效缓存并刷新；刷新失败不回滚已接受的写、也绝不重发写请求，只显示现有缓存/错误重试入口。唯一例外是曲目排序：必须等详情读回完整顺序与提交一致才宣告成功，否则恢复旧序并 toast `Try Again`（同样不自动重发）。
- 归属校验：只有 `NE_ROW_OWNED`（或详情 `creator.userId == 当前 uid` 且非收藏）的普通歌单独有的编辑/删除/加歌/移除/排序入口；Favorites（`specialType == 5` / `NE_ROW_LIKED`）不删除、不改名、不排序、不 Collect；非自有歌单只提供 Collect/Uncollect 与只读歌曲操作。
- 列表缓存继续受 1 MiB/文件、256 文件、16 MiB 总量限制；歌单详情完整曲目快照最多 `NE_ROWS_MAX` 1000 首；写请求的完整 id 列表有界（用户歌单与曲目各 ≤1000 个 id）。
- cookie/日志/toast 不输出 cookie、签名 URL 或私密文本；写请求失败保留旧状态，写成功后按上节规则保留已接受状态（曲目排序例外要求读回一致，读回失败恢复旧序）。
- 不扩大全局绘制范围或主循环；新控件默认隐藏且 insensitive；标题/行布局与已有 NetEase 页面共享同一套 painter 和几何。
- 真实网易云写通道（明文 `/api/` 表单 + cookie + csrf）与仓库现有 `manipulate/tracks` 保持同一约定；仓库测试是 Unicorn + 脚本服务器，真实账号写入必须在实现验收时单独确认，不能把模拟测试当线上证明。

## Approaches

- **方案 1：在现有网易云页面栈上补齐（已选）**。沿用 `nepage.c` 的 `NP_*` 页面、共享网格/列表、视图排序卡、选择模式、键盘、picker、行菜单与缓存，补动作行、编辑模式、管理器、详情元数据和新 API 任务。外观/交互照本地，不动本地 SQLite 歌单页。
- **方案 2：把网易云接成 `lib_src_t` 歌单源**，直接复用本地 Playlists/Songs 页。视觉最接近本地，但要改共享本地页面、给本地专属按钮加分支，并处理流式歌曲行与本地队列/扫描/数据库假设，回归面大，未选。
- **方案 3：复制一份本地歌单页给网易云**。布局几乎照搬且隔离，但页面、资源和维护量翻倍，两边容易漂移，未选。

方案 1 内已定的实现取舍（我的决定）：

- 不新增本地式歌单 mosaic 头部；NetEase 歌单页保持现有大标题/行布局，通过 `...` 卡片动作行与本地风格的模式（Edit、Manage、选择/编辑底栏）提供操作，避免改动整个 NetEase 列表几何与缓存命中路径。
- 「编辑歌单信息」用现有页面栈里的一个菜单式子页 + 全局键盘 + 隐私二选一卡片实现；不改成多行表单或新窗口。
- 歌单列表动作卡用本地 Playlists 页的 list-plus 玻璃按钮（x 168）打开，沿用共享卡片与玻璃；`...` 仍是 View & Sort 卡。
- 收藏/取消收藏入口在歌单详情页卡片动作行与 Subscribed Playlists 管理模式（批量）；不新增歌单行长按菜单。取消收藏先确认（App 行为），收藏直接提交。
- 删除批量只用作曲目/歌单单个删除接口顺序执行（不接返回 200 却不生效的批量 `playlist/remove`）；Subscribed 批量取消收藏同样逐个顺序调用 unsubscribe。
- 自有歌单详情的 4 个卡片动作槽为 **Select / Edit / Edit Info / Sort**；**Delete Playlist** 作为 Edit Info 页末尾的红色动作行（确认后删除），与列表管理模式删除互为补充。
- 「更改歌曲排序」的按字段/无音源置底通过同一条 `manipulate/tracks` `op=update` 完整曲序提交（客户端计算新顺序）实现；与手动拖拽一样要求完整同集快照 + 写后读回比对，不完整/超过 1000 首或读回不一致时拒绝并提示。现有 View & Sort 的 Title/Artist/Album 仍只是显示排序，不冒充云端重排。
- 曲目排序使用官方客户端实证的 `manipulate/tracks` `op=update` 形式（数字 id 数组），并强制完整同集快照 + 写后读回比对。

## App 功能与本设计对照

| 网易云 App 歌单操作 | 本地 UI 参照 | 本设计 |
|---|---|---|
| 新建歌单（名称、公开/私密） | Playlists list-plus 动作卡 New Playlist + 键盘 | Created Playlists list-plus 卡 **New Playlist** → 键盘 → Public/Private 卡；picker 顶部 New Playlist 同样流程并在新建后自动加入所选歌曲 |
| 删除歌单 | 详情/首页长按删除、选择模式 Delete | 自有歌单 Edit Info 页末尾 **Delete Playlist**（确认）；Created Playlists 管理模式多选后底部 Delete |
| 管理歌单（排序 + 删除 / 取消收藏） | Playlists 选择模式 / Songs Edit 的 drag handle | Created Playlists list-plus 卡 **Manage Playlists**：勾选 + 底部 Delete，列表模式且默认排序下 handle 拖拽排序；Subscribed Playlists list-plus 卡 **Manage Playlists**：勾选 + 底部 Uncollect |
| 编辑歌单信息（名称/简介/标签/隐私） | Songs 编辑模式改名 + 键盘；设置页行式菜单 | 自有歌单详情卡 **Edit Info** → `NP_PLAYLIST_INFO` 行式页面：Name/Description/Tags 用键盘，Privacy 用二选一卡；每项立即提交；末尾红色 Delete Playlist |
| 收藏 / 取消收藏歌单 | Pin/Unpin 的单行动作卡样式 | 非自有歌单详情卡 **Collect** / **Uncollect**（取消先确认）；Subscribed 管理模式批量 Uncollect（确认）；成功后刷新订阅列表缓存 |
| 添加歌曲 | 选择模式 Add to Playlist、picker New Playlist、Songs Edit `+` / 空歌单 Add Songs 行 | 歌曲行菜单与选择模式打开 picker（新增 New Playlist 行）；编辑模式 `+`/空歌单 Add Songs 打开搜索加歌页，点行直接加入并显示勾选 |
| 从歌单移除歌曲 | 曲目行菜单 Remove from Playlist、选择模式删除、Edit Delete | 自有歌单曲目行菜单 **Remove from Playlist**；选择模式 Remove；编辑模式 Delete 批量确认 |
| 更改歌曲排序（手动） | Songs Edit 拖拽 handle（`lift.c`） | 自有歌单编辑模式拖拽 handle；提交完整曲序并读回比对 |
| 更改歌曲排序（按收藏时间 / 单曲名 / 专辑名 / 歌手名 / 无音源置底） | 设置页行式菜单 + 本人列表 rename 键盘 | 自有歌单详情卡 **Sort** → `NP_PLAYLIST_SORT` 行式页面：Manual Sort（关闭并进入 Edit）/ 收藏时间新→旧、旧→新 / 按单曲名 / 按专辑名 / 按歌手名 / 无音源歌曲置底；选择后计算完整新曲序并提交同一 `op=update` 曲序任务，读回一致才成功 |

## 详细设计

### 1. API 任务与数据

新增独立结果 kind（页面按 kind/gen 取结果、丢弃过期结果）：

| 操作 | kind / 接口函数 | 端点与表单 | 结果与错误 |
|---|---|---|---|
| 新建歌单 | `NE_KIND_PLAYLIST_CREATE` / `ne_api_playlist_create(name, privacy, gen)` | `POST /api/playlist/create`：`name`（1..63 字节去空白、无控制字符）、`privacy=0\|10`、`type=NORMAL`、`subType=NORMAL`、`csrf_token`（来自 `__csrf` cookie） | 解析顶层 `id` 或 `playlist.id` 到 `result.id`；业务码非 200/无有效 id 视为失败 |
| 删除歌单 | `NE_KIND_PLAYLIST_DELETE` / `ne_api_playlist_delete(pid, gen)` | `POST /api/playlist/delete/?pid=<id>` 空 body（官方客户端实证为 query `pid`、无 token）；pid 白名单校验 | 业务码 200 成功；401/301 映射 auth/blocked；一次只删一个 |
| 改名称 | `NE_KIND_PLAYLIST_UPDATE` / `ne_api_playlist_meta(pid, op, text, gen)`，`op=NAME` | `POST /api/playlist/update/name`：`id`、`name`、`csrf_token` | 业务码 200；文本上限 63 字节 |
| 改简介 | 同上，`op=DESC` | `POST /api/playlist/desc/update`：`id`、`desc`（可为空，最多 `NE_DESC_MAX` 255 字节，键盘 `KB_LONG` 同限）、`csrf_token` | 同上 |
| 改标签 | 同上，`op=TAGS` | `POST /api/playlist/tags/update`：`id`、`tags`（`;` 分隔，去空段，最多 `NE_TAGS_MAX` 255 字节，键盘 `KB_LONG` 同限）、`csrf_token` | 同上；官方标签校验失败按业务错误提示 |
| 改隐私 | 同上，`op=PRIVACY` | `POST /api/playlist/update/privacy`：`id`、`privacy=0\|10`、`csrf_token` | 同上 |
| 收藏 / 取消 | `NE_KIND_PLAYLIST_SUB` / `ne_api_playlist_sub(pid, collect, gen)` | `POST /api/playlist/subscribe`（收藏）或 `/api/playlist/unsubscribe`（取消）：`id`、`csrf_token` | 业务码 200；订阅请求的 Cookie 头按外部实证去掉 `os=pc`（保留设备 cookie），其余请求不变；不自动重试，405/限流映射失败 |
| 歌单列表排序 | `NE_KIND_PLAYLIST_ORDER` / `ne_api_playlist_order(ids, nids, gen)` | `POST /api/playlist/order/update`：`ids=<JSON 数组，数字 id 按完整自有歌单顺序>`、`csrf_token` | 业务码 200 即接受并保留页面内存中的新顺序（不强制读回）；只接受完整非 liked 自有歌单 id 集合；后台刷新失败保留新顺序、不重发 |
| 曲目排序 | `NE_KIND_PLAYLIST_TRACK_ORDER` / `ne_api_playlist_tracks_order(pid, ids, n, gen)` | `POST /api/playlist/manipulate/tracks`：`op=update`、`pid`、`trackIds=<JSON 数组，数字 id 按完整曲序，不加引号>`、`imme=false`、`ex=false`、`csrf_token` | 仅当提交集合与当前详情 `trackIds` 完整快照完全同集（同数量、同成员）时发出；响应 200/514/518 都只视为待确认，必须重新读取详情并比对完整顺序；不一致/读取失败 toast `Try Again` 并恢复旧行 |

- 端点与表单来源：读取与 `manipulate/tracks add/del` 沿用仓库现有约定；删除、曲目 `op=update` 与歌曲 `trackIds` 形式有官方客户端实证；`create`、`update/name`、`desc/update`、`tags/update`、`update/privacy`、`subscribe/unsubscribe`、`playlist/order/update` 尚未在真实账号写入验证，只在实现验收时单独核对，测试使用脚本服务器；**任何接口失败都不回退本地数据/本地 stock 操作**，只提示失败。
- 所有请求沿用现有 `ne_fetch` 约定：HTTPS、cookie jar、iPhone UA、Referer、禁重定向、超时、2 MiB JSON、403/guard/kill switch 拒绝、`ne_parse_login_code` 业务码映射。写请求统一带 `csrf_token`（除删除按官方实证不带），不重试。
- 写任务字段放进 `ne_job_t`：`subop`（int）、`privacy`（int）、`text[NE_TEXT_MAX=512]`；排序类任务持有按需分配的 JSON id 字符串（≤ `NE_ORDER_JSON_MAX` 24 KiB，随 job 入队/取消/完成释放），调用方按 `NE_ROWS_MAX` 1000 个 id 上限校验；一次只允许一个排序写请求在途。
- 写成功后的状态与刷新（读回失败不回滚已接受的写、不重发）：
  - **创建**：业务码 200 且解析到有效新 id 即接受；只在页面内存中把该行插入 Created 列表并打开新歌单页，随后失效 Created/详情缓存并刷新（不改任何本地存储）；刷新失败停留在新页显示错误/重试，不再次发送创建（避免重复歌单）。
  - **删除**：每个 id 业务码 200 即接受；从当前页面行移除并 toast 成功，刷新列表；刷新失败保留页面内存中的移除结果并显示错误/重试，不再发送删除。
  - **信息编辑（名称/简介/标签/隐私）**：业务码 200 即接受；立即更新本页行值与帧标题，失效详情/列表缓存并刷新详情；刷新失败保留已接受的值，不重发写；刷新返回的规范值覆盖显示。
  - **收藏/取消**：业务码 200 即接受；翻转当前按钮/标志并 toast `Collected`/`Uncollected`，失效 Subscribed/详情缓存并刷新；刷新失败保留已翻转状态，不重发写。
  - **歌单列表排序**：业务码 200 保持页面内存中的新顺序；失败恢复落点前顺序，不重发。
  - **曲目排序**：业务码 200/514/518 仅表示可读回确认；强制重新读取详情并比对完整曲序，完全一致才保留新序并结束；不一致、业务失败或读回失败都恢复旧序并 toast `Try Again`，不自动重发。
- **歌单详情元数据**：扩展 `NE_SCOPE_PLAYLIST_TRACKS` 结果，在 `ne_result_t` 中增加有界 `ne_playlist_info_t`：`name`（详情 `playlist.name`，≤ `NE_TITLE`）、`owned`（`creator.userId == 当前 uid` 且非 `subscribed`）、`subscribed`、`privacy`、`description`、`tags`（由 `tags[]` 用 `;` 连接）、`track_count`、完整曲序快照 `ids[][]`/`n`/`complete` 以及每条曲目的 `added_at`（`trackIds[].at` 秒/毫秒转换为秒）与 `unavailable`（`privileges[]` 中对应 id 的 `st < 0`；缺失按可用）（`trackIds[]` 全部为有效唯一 id、数量等于 `trackCount`、数量 ≤ `NE_ROWS_MAX`；任一条件不满足即 `complete=0`，不缓存半截快照）。`ne_refill_playlist` 复用同一套 `trackIds` 解析与补歌流程；结果随 `ne_result_free` 释放。
- 列表缓存升级为 `M1NL4`：头部增加 `detail_flags`（既有行标志位之外记录详情的 owned/subscribed/private 位），仅详情 scope 写入；旧 `M1NL3` 按现有「旧格式/损坏即未命中并删除」处理，不迁移。详情缓存命中先显示曲目；需要完整元数据/快照的页面动作（Edit Info、Edit、Sort、Add Songs、拖拽排序）若当前页面没有本次会话的新鲜详情结果，会发一次强制详情请求，在结果到达前显示 Loading/禁用动作，失败显示重试。
- 页面持有单一 pending 写状态：`write_kind/write_gen/write_deadline`（沿用现有 `album_sub_pending` / `np_edit` 的定时与释放模式）；离开页面、Back、登出、auth gen 改变、kill switch 时丢弃排队结果；15 s 无结果按失败收尾。写等待期间忽略重复触发；菜单/选择/编辑操作可继续浏览但不并发发写。

### 2. 页面与交互

#### 2.1 导航栏、动作卡与 Created/Subscribed 列表

- 在 `m1plus_nemusic` 的导航栏胶囊左侧 x 168 增加只图标玻璃 **list-plus** 按钮（与本地 Playlists 的 `btn_plactions` 同位置同图形），在 `NP_MY_CREATED` 与 `NP_MY_SUBSCRIBED`（非 picker、非选择/管理模式）显示；当前该槽在这些页面为空，小标题宽度规则不变。`...`（x 214）继续打开 View & Sort 卡。
- list-plus 打开共享 `vs_card` 的**动作卡模式**（不复用 `...` 的视图/排序行，只显示动作行，玻璃与本地 Playlists 动作卡一致；该模式只提供几何/皮肤，动作槽只接网易云回调，不接本地 `pl_*` 动作）：
  - Created：**New Playlist**（图标 list-plus/plus）与 **Manage Playlists**（图标编辑/排序）。
  - Subscribed：只有 **Manage Playlists**（进入批量取消收藏，见 2.2）。
  - **New Playlist**：打开本地同款键盘（title `New Playlist`、hint `Enter a playlist name`、Done 按钮）；Done 非空去空白后进入 Public/Private 二选一卡（同卡片两个动作行 `Public`/`Private`，默认高亮 `Public`；点高亮项或 `Private` 都提交，Back/点外取消）。成功后失效缓存并刷新 Created 列表、打开新歌单的空详情页（与本地新建后打开空歌单一致）；失败 toast `Try Again` 留在列表。
  - **Manage Playlists**：进入管理模式（见 2.2）。空列表也可进入（无标记可做）。
- 动作卡与 View & Sort 卡互斥：打开其一先关闭另一张；Back 先关卡片。选择/管理模式隐藏 list-plus、`...` 与卡片。
- 播放列表行现有打开详情的点击不变。
- **picker 复用**：`NP_MY_CREATED` 在 `pick=1` 时保持现有缓存/只读 picker 行为，导航栏无 `...`、无 list-plus；列表顶部加一行合成 **New Playlist**（与本地 picker row 0 相同：深色圆角 plus 图标、无计数、无勾选框）。点击走新建流程（键盘 → Public/Private 卡），创建成功后直接把 picker 携带的歌曲 id 用现有 `ne_api_playlist_edit` `op=add` 分批加入新歌单；全部成功 toast `Added to Playlist` 并关闭 picker 回到来源页（与点击已有歌单作为目标一致），失败 toast `Try Again` 并留在 picker。New Playlist 行不写入列表缓存、不能被选中为已有歌单。

#### 2.2 Manage Playlists 模式（Created / Subscribed Playlists）

本地乐曲 Edit/Manage 的交互移植到歌单列表：

- 进入时：若当前歌单组显示排序不是 `Default`，把排序重置为 `Default`（保留视图状态，列表回到顶部）；清空选择位；进入共享 `m1_sel` 风格选择模式：Back 变玻璃 ×，标题在 0 选中时为 `Select Items`、有选中时为 `%d Selected`，右侧 `Select All`/`Deselect All` 玻璃药丸，隐藏 list-plus/`...`/Now Playing；底部 64 px 栏居中一个玻璃药丸：Created 为 **Delete**，Subscribed 为 **Uncollect**（无选中时变暗不可点）。
- Grid 视图：格子右下角绘制 26 px 圆形勾选标记（本地 Playlists 同款），点击格子切换标记，无填充；List 视图：行左侧 30 px 标记列，文字/封面右移，已标记行浅白底，点击行切换标记。只有歌单行可标记。
- **Favorites 行**：Created 列表首行的 liked 歌单（`NE_ROW_LIKED`）在管理模式中保持显示但不可标记、不画 handle、不参与拖拽与 `ne_api_playlist_order` 的 id 集合（payload 只含非 liked 的 owned 创建歌单，按完整顺序）；始终由服务端/列表规则保持在首位，不随管理排序移动。
- **拖拽排序（仅 Created）**：仅当视图为 List、排序为 Default、且 Created 歌单已完整加载（无 `page_more`、无 `truncated`、未超过 1000 条）时，每个可排序行（非 liked）右侧绘制本地同款 drag handle（20 px 三横条，热区 x 262..310，行文字裁到 262）；用共享 `lift.c` 的按下即离、边缘滚动、落点计算。管理中若还有下一页/截断，进入时自动顺序取完剩余页（保留 Loading/失败重试；失败或超过 1000 条则不显示 handle）。落点改变时立即更新页面内存中的 API 顺序（连同滚动位置/标记跟随行移动），发 `ne_api_playlist_order` 提交完整非 liked Created id 顺序；成功后不做额外动作；失败恢复落点前顺序并 toast `Can't reorder playlist`。拖拽进行中或排序请求在途时忽略新的拖拽/删除。Subscribed 模式无 handle、不发送歌单顺序请求。
- **批量删除 / 批量取消收藏**：点击底部药丸：无选中时无效；有选中时 `pod_confirm` 单数 `Delete Playlist?` / 复数 `Delete %d playlists?`（Created）或单数 `Uncollect Playlist?` / 复数 `Uncollect %d playlists?`（Subscribed）；Yes 后对已标记 id 逐个顺序发 `ne_api_playlist_delete` 或 `ne_api_playlist_sub(..., collect=0)`（同一时刻一个），全部结束后失效缓存、刷新列表并按结果：全成功 toast `Playlist Deleted`/`Playlists Deleted` 或 `Uncollected`/`Uncollected Playlists` 并退出模式、回到列表顶部并清除标记；任一失败 toast `Try Again`，刷新列表并保留仍存在的标记。
- Grid 视图或列表被排序时仅能做删除/取消收藏；Back/× 退出模式并恢复标记前的布局与卡片。页面切换、登出、destroy 清理模式状态。

#### 2.3 歌单详情页（NP_PLAYLIST_TRACKS）的卡片动作

- `m1plus_nemusic` 的共享视图排序卡扩展到 4 个动作槽（与本地 Playlists 动作卡相同的 10 行布局）；`viewsort.c` 的动作卡模式只提供几何/皮肤与通用回调，NetEase 动作槽只接本设计的网易云回调（绝不调用本地 `pl_on_actions`/`pl_import`/`pl_delete`/`stock_playlist_export`）；现有歌曲卡仍只有 Select，专辑卡仍是 Select + Add/Remove My Albums。
- 歌单详情页的 `...` 卡（排序行不变）动作行按状态：
  - 自有普通歌单（owned 且非 liked）：**Select**（现有选择模式）、**Edit**（进入编辑模式，2.4）、**Edit Info**（打开 `NP_PLAYLIST_INFO`，2.5，末尾含 Delete Playlist）、**Sort**（打开 `NP_PLAYLIST_SORT`，2.6）。
  - 非自有歌单（详情元数据已加载且非 liked）：**Select** + **Collect**（未收藏，直接提交）/ **Uncollect**（已收藏，先 `pod_confirm` `Uncollect Playlist?` 再提交）。成功后失效 Subscribed/Created/详情缓存并重新加载当前详情（按钮与标志按已接受状态/读回更新）；失败 toast `Try Again`。
  - Favorites / liked：只有 **Select**（及现有视图排序）；不显示编辑、删除、Collect。
  - 其他歌曲列表（专辑/歌手热门/每日推荐/榜单/搜索歌曲等）保持现有动作组（专辑的 Add/Remove My Albums 不变；榜单等非歌单页不出现歌单动作）。
- 自有空歌单详情页：无 Play/Shuffle 药丸、无行时，在内容顶部绘制一行与本地 Add Songs 行相同风格的 **Add Songs**（深色圆角方块 + 加号图标 + 标题）；点击打开加歌搜索页（2.7）。非自有空歌单保持 `No Results`。
- 详情元数据未加载（缓存命中但没有新鲜结果）时：只为按来源已知的 `owned` 显示 Edit/Edit Info/Sort；Collect/Uncollect 在元数据到达前隐藏；进入需要详情快照的动作先触发强制刷新并显示 Loading/失败重试。

#### 2.4 自有歌单编辑模式（Edit）

- 从卡片 **Edit** 进入；关闭卡片，若歌曲列表显示排序不是 `Default` 则重置为 `Default`（列表回到顶部），隐藏 Play/Shuffle 药丸与 `...`/list-plus，进入共享选择模式（`m1_sel`），Back 变成玻璃 ✓（本地 Edit 同款），标题 `Select Items`/`%d Selected`，右侧 `Select All`/`Deselect All`。
- 每行曲目左侧 26 px 圆形标记列/行浅色底，点击行切换标记；只有曲目行可标记。底栏 64 px 两个玻璃按钮：左侧红色垃圾桶 **Delete**（无标记变暗不可点）、右侧 **+**（16 px plus，Add Songs）。
- **拖拽排序**：只有详情完整快照到达（`info.complete==1`）且列表未截断时显示行右侧 handle（20 px 三横条，热区 262..310，文字裁到 262）；否则不显示 handle，若用户从卡片进入时快照缺失则先请求强制详情并显示 Loading/重试，结果到达后再显示。拖拽使用共享 `lift.c`（按下即离、边缘滚动、落点）；落点改变时页面内存中的行顺序与标记跟随移动，随即发 `ne_api_playlist_tracks_order` 提交完整曲序（当前完整 id 集合，顺序为新顺序）；等待/成功后重新加载详情（保留编辑模式、按 id 保留仍存在标记、保持滚动夹紧），成功 toast 不弹；失败恢复旧顺序/旧标记并 toast `Try Again`。非完整快照、排序请求在途时禁止拖拽。拖拽/提交绝不触碰本地 SQLite、`toolsUpdateDbTable`、`so_reorder_rows` 或本地排序/元数据文件。
- **Delete**：有标记时 `pod_confirm` 现有单/复数文案 `Remove 1 song from this playlist?` / `Remove %d songs from this playlist?`；Yes 后按现有 `np_edit` 分批流程（每批 ≤32 id，`op=del`）移除；全部成功 toast `Removed from Playlist`、刷新详情、保持 Edit、清空标记；失败 toast `Try Again` 并按现有恢复逻辑保留/还原标记。等待期间忽略重复点击；Back/离开页面取消未发批次。
- **+**：打开 Add Songs 搜索加歌页（2.7），目标为当前歌单；返回时刷新详情并保持编辑模式/标记（按 id 保留）；新加入歌曲出现在末尾。
- 退出：Back/✓ 退出编辑模式，恢复药丸、`...`、list-plus（若适用）与布局，滚动夹紧；退出前若有在途写则丢弃结果并恢复旧状态。

#### 2.5 编辑歌单信息页（NP_PLAYLIST_INFO）

- 新页面栈帧 kind `NP_PLAYLIST_INFO`，id/标题为当前歌单；大标题 `Edit Playlist Info`；基本样式复用现有行 painter 与 chevron 行（24 px 图标 x16，标题/值在 x56，细线，chevron）；进入时若无新鲜详情结果，显示 Loading 并强制请求详情；失败显示映射错误，点击状态区重试。
- 行内容（从上到下；每行初值与显示以最近一次新鲜详情为准，详情元数据 `name` 同样用于改名后的规范显示）：
  1. **Name**：sub 为当前名称；点击打开键盘（title `Rename Playlist`、hint `Enter a playlist name`、初值当前名、标准 `KB_MAX` 63 字节）；Done 去空白后 1..63 字节；同名 no-op；否则发改名，成功后更新本帧与背后同一歌单详情帧的标题、失效列表/详情缓存并刷新列表（返回后可见新名）；刷新返回的 `name` 覆盖显示。
  2. **Description**：sub 为当前简介（空时显示占位 `Add a description`），过长只做显示截断；点击键盘（title `Description`、初值当前简介、`KB_LONG`，硬限 255 字节，输入上限由键盘生效，不静默截断用户文本、Done 可空）；发简介更新，成功后更新本页值并失效详情缓存。
  3. **Tags**：sub 为当前标签（`;` 连接；空时 `None`）；点击键盘（title `Tags`、hint `Separate tags with ;`、`KB_LONG` 硬限 255 字节）；Done 去空白、去空段、按 `;` 重拼；发标签更新，成功/失败同规则；官方标签不接受时显示 `Try Again` 并保留旧值。
  4. **Privacy**：sub 显示 `Public`/`Private`；点击打开同一张二选一动作卡（`Public`/`Private`）；新建卡默认高亮 `Public`（点击高亮项或 `Private` 都提交创建，不自动提交），本页编辑卡高亮当前值（点击当前值等同 no-op 关卡片，点击另一个值才发隐私更新 `0`/`10`）；成功后更新本页并失效详情缓存；失败保留旧值 `Try Again`。
  5. **Delete Playlist**（末尾单独一组，红色文字/图标）：点击 `pod_confirm` `Delete Playlist?`；Yes 后发删除，成功后关闭本页与背后的歌单详情页并返回列表刷新，失败 toast `Try Again` 留在页面；等待期间禁用其他行。
- 每项提交时禁用其他行/按钮并忽略重复点击；Back 返回歌单详情（详情页因缓存失效重新加载）。任何字段写失败都只保留旧显示，不发第二次请求。

#### 2.6 更改歌曲排序页（NP_PLAYLIST_SORT）

- 新页面栈帧 kind `NP_PLAYLIST_SORT`，id/标题为当前歌单；大标题 `Change Song Sort`；与 `NP_PLAYLIST_INFO` 相同的行式菜单/chevron 样式（无新窗口）。进入前若无新鲜详情结果或完整快照缺失，先强制请求详情并显示 Loading/重试；完整快照门槛同 2.7（不完整/超过 1000 首 toast `Playlist is too large`，不显示可提交项）。
- 行内容（从上到下；只在自有普通歌单可见）：
  1. **Manual Sort**：关闭本页并进入歌单编辑模式（2.4），由拖拽 handle 完成手动排序。
  2. **Added Newest First** / **Added Oldest First**：按 `trackIds[].at`（缺失视为 0，排在最后/方向规则按缺值置后）稳定排序，同值保持 API 顺序；方向与名称沿用 App 文案。
  3. **By Song Title** / **By Album** / **By Artist**：按 `title` / `album` / 歌手（`sub`）使用与本地 `cc_name_keys`/`cc_key_cmp` 相同的名称排序（缺失文本置后）；同值保持 API 顺序。
  4. **Keep Unavailable Songs Last**：把 `unavailable`（`privileges[].st < 0`，缺失按可用）的曲目移到末尾，两组内部保持当前 API 顺序。
- 选择一项后（非 Manual）计算完整新曲序：id 集合必须与当前完整快照完全同集（同数量、同成员），新顺序与原顺序相同则不发请求直接返回；否则发 `ne_api_playlist_tracks_order` 全量提交，读回完整曲序完全一致才成功并关闭本页返回歌单详情（新顺序显示为 API 顺序）；失败/读回不一致恢复旧序、toast `Try Again` 并留在本页。等待期间忽略重复点击并禁用行；写回绝不改本地库或本地排序文件。

#### 2.7 歌曲添加 / 移除入口

- **歌曲行菜单**：在网易云歌曲行 sheet（浏览/搜索歌曲/Cached Songs；Downloads 页保持任务菜单）现有组后增加 **Add to Playlist**（用本地同款图标/文案，选择当前歌曲 id 打开 picker）；在自有歌单曲目页额外在末尾单独一组显示红色 **Remove from Playlist**（本地同款 `list-x`/红色，保留分组细线），点击无确认直接发移除（复用 `np_edit` 单条流程），等待期间忽略重复；成功 toast `Removed from Playlist`、刷新详情并保持滚动；失败 `Try Again` 恢复行。Favorites 页曲目只有 Unlike，不显示 Remove；非自有歌单页不显示 Remove。
- **选择模式 Add to Playlist**：保持现有行为；目标 picker 现在带 New Playlist 行（2.1）。选择模式 Remove 仍只属于 self-owned playlist（`np_can_remove_playlist`），批量移除沿用现有分批流程与 toast/恢复。
- **完整快照门槛**：Add Songs（编辑模式 `+`、空歌单 Add Songs 行）、曲目拖拽排序与 Sort 页的自动排序都要求详情完整快照（`complete == 1`，即曲目数 ≤ 1000 且 `trackIds` 与 `trackCount` 一致）。快照缺失/暂时加载失败时先发强制详情请求并显示 Loading/重试；仍不完整（`trackCount > NE_ROWS_MAX` 或截断）时拒绝进入/执行并 toast 新文案 `Playlist is too large`，不显示加号/勾选或 handle，避免对未展示曲目给出错误成员标记或排序。
- **Add Songs 搜索加歌页**：复用现有网易云搜索页/结果帧（数据只来自网易云 `/api/search/get` `type=1` Songs 结果；不使用本地库扫描、本地 Songs 页或本地媒体查询），新增“加歌目标”状态（帧携带 `add_pid` 与歌单名）：
  - 从自有歌单编辑模式 `+` 或空歌单 Add Songs 行进入（先通过完整快照门槛）；强制 Songs 分类（隐藏/不显示分类 chip 与 Play/Shuffle 药丸），导航栏左侧为玻璃 ✓（本地 Add Songs 同款 check disc），标题 `Add to <name>`（超长省略），中间/顶部保留搜索输入框（点击键盘输入，沿用上次查询/清空规则）；无查询时可显示 `No Results` 或上次查询结果。
  - 进入时使用该歌单完整曲序快照作成员集合；歌曲行右侧不显示 `...`，改画与本地 Add Songs 相同的 24 px 标记：未在歌单 = 白色 circle-plus，已在歌单 = 灰色 circle-check；已加入行点击无效，未加入行点击发 `ne_api_playlist_edit` add 单曲（复用 add 流程/失败回滚），成功后立即变为 check 并 toast `Added to Playlist`；等待期间忽略其他行点击；失败 toast `Try Again` 保持加号。
  - 搜索分页/缓存/错误/空状态沿用现有搜索结果规则，但结果列表缓存键仍按查询/分类；返回（✓/Back）恢复歌单详情（由详情页重新加载并保留编辑模式/标记）。
- **从 picker 新建并加入**：见 2.1；创建成功后若加入批次部分失败，播 `Try Again` 并保留 picker、新歌单已存在并可再次点击；不自动删除新歌单。

#### 2.8 收藏与列表缓存刷新

- Collect/Uncollect 成功路径：业务成功后更新当前详情帧 `subscribed` 标志（Uncollect 先确认），使 `Subscribed Playlists` 缓存失效，下次打开/返回可见；若当前在新歌单列表内或详情页刷新则按新状态显示 Collect/Uncollect 按钮；失败不翻转标志。
- 创建/删除/改名/编辑/增删曲目/排序涉及的所有列表缓存失效沿用 `np_invalidate_playlist_cache` 与 `np_invalidate_playlist_lists` 思路扩展，新增 Search Playlists 与 Personalized 相关键（这些列表无 uid 时公开缓存，按现有 key 与 owner 规则失效）。只失效/重写网易云自己的 `ne-lists` 等缓存，绝不触碰 `/mnt/data/database.db`、本地视图/排序/元数据文件、本地 Favorites 或 pins。

### 3. 涉及文件

| 文件/模块 | 改动 |
|---|---|
| `patch/neapi.c` / `.h` | 新任务 kind 与函数（create/delete/meta/subscribe/order/list order/tracks order）；详情元数据与完整快照解析（含 `added_at`/`unavailable`）；csrf、订阅去 `os=pc` 的 cookie 头、错误映射、结果释放；排队 buffer 上限 |
| `patch/neparse.c` / `.h` | 解析 create id；详情 `playlist` 元数据、`tags[]`、`description`、`privacy`、`creator.userId`/`subscribed`、完整 `trackIds` 快照（`id`/`at`）与 `privileges[].st`；`M1NL4` 兼容 |
| `patch/nelist.c` | `M1NL4` 头部字段与旧格式处理、详情 flags 存取 |
| `patch/nepage.c` | list-plus 动作卡、新建键盘/隐私卡、picker New Playlist、Manage 模式（Created 标记/Delete/lift 排序；Subscribed 标记/Uncollect）、详情卡动作、Edit 模式（标记/Delete/+ /lift 曲序）、`NP_PLAYLIST_INFO` 页面（含 Delete Playlist）与键盘/隐私编辑、`NP_PLAYLIST_SORT` 页面与五种自动排序、Collect/Uncollect（取消确认）、Add Songs 搜索加歌模式、歌曲行菜单 Add/Remove、空歌单 Add Songs 行、单一写 pending 状态与刷新/回滚、缓存 key |
| `patch/nelogin.c` 或 `neplay.c` | auth gen/离开/guard 清理写 pending 与排序/编辑状态（按现有模式） |
| `tools/pod_ui.py` | `m1plus_nemusic` 加 list-plus 按钮、动作卡 4 槽位与所需隐藏控件/玻璃切片；保持默认隐藏 insensitive |
| `tools/pod_pages.py`、`tools/pod_i18n.py`、`tools/mod_icons.py` | 新页面/图标/按钮名若有则在注册表登记；新文案 13 语言（`Edit Playlist Info`/`Name`/`Description`/`Tags`/`Privacy`/`Public`/`Private`/`Collect`/`Uncollect`/`Collected`/`Uncollected`/`Uncollect Playlist?`/`Uncollected Playlists`/`Manage Playlists`/`Change Song Sort`/`Manual Sort`/`Added Newest First`/`Added Oldest First`/`By Song Title`/`By Album`/`By Artist`/`Keep Unavailable Songs Last`/`Playlist is too large`/复数删除与加入标题等）；复用已有 Delete/Remove/New Playlist/Try Again/Can't reorder playlist 等文案 |
| `tools/preview/preview_netease.py` | 新动作卡、Subscribed 管理模式、编辑信息页、排序页、编辑模式、加歌搜索、picker New Playlist 预览 |
| `test/pod/netease.py` | 新 API 表单/解析/错误、页面与模式、缓存/回滚测试，更新受影响的菜单/导航/卡片断言 |
| `docs/modules/netease.md`、`docs/recipes.md` | 当前行为、接口表、限制、已知缺口；若有新注册表/触点同步 recipes |

需要的本地复用组件：`viewsort.c`（共享卡片动作模式/4 槽）、`rowmenu.c`（行 sheet/弹窗）、`keyboard.c`（`keyboard_open`，非模态）、`selmode.c`（选择/编辑栏）、`lift.c`（拖拽 handle）、`azlist.c`、`grid.c` 行/网格 painter、现有 `np_err_key`/`pod_confirm`/`pod_toast`。这些组件不增加本地页面专属分支；如需小导出只加通用接口并保持本地行为不变。

### 4. 测试与验证

- 在 `test/pod/netease.py` 增加/扩展 Unicorn 用例：
  - 新 API 任务：表单字段/编码/csrf、订阅 Cookie 无 `os=pc`、删除 query、创建 id 解析失败、业务码/HTTP/guard/网络错误映射、写任务单飞与丢弃、buffer 上限与释放、`M1NL4` 往返/旧格式丢弃。
  - Created 列表 list-plus 与动作卡：New Playlist 键盘/隐私卡/同名/空名/超长/失败；创建成功后列表刷新与新页；Manage 模式标记/Select All/单删与批删确认/部分失败；列表完整性/默认排序/列表视图对拖拽 handle 的限制；落点更新、顺序请求失败回滚与 `Can't reorder playlist`；Grid 标记与无 handle；Favorites 不可标记/无 handle/不在顺序 payload。
  - Subscribed 列表：list-plus 只有 Manage；管理模式无 handle/不排序；批量 Uncollect 确认/逐条请求/部分失败/清空标记；详情 Uncollect 先确认。
  - picker：New Playlist 行位置/点击、创建成功后自动加入与关闭、加入失败保留；picker 列表/缓存不受合成行影响；空/加载/错误。
  - 详情卡：owned（Select/Edit/Edit Info/Sort）/non-owned（Select/Collect 或 Uncollect）/liked（仅 Select）的动作组合与元数据加载中状态；Delete 在 Edit Info 页末尾确认/成功/失败；Collect/Uncollect 标志与缓存失效；Favorites 无编辑/收藏。
  - Edit 模式：药丸/卡片隐藏、勾选、Delete 分批与确认/失败恢复、`+` 返回保留标记；空歌单 Add Songs 行；Add Songs 搜索加歌页只走网易云搜索/分类固定/标题/标记/加歌成功与失败/已在歌单不重复；行菜单 Add/Remove 的组合与可见性。
  - 编辑信息页：四行显示/键盘初值与裁剪/隐私二选一/提交失败保留旧值/并发忽略/标题与缓存刷新；完整快照缺失时强制详情 Loading/重试。
  - 曲目排序：完整快照校验（缺 trackIds、重复、count 不等、>1000 拒绝/无 handle）、提交全序数字 JSON、成功读回、514/518 需读回、读回不一致/失败回滚；Sort 页 Manual 进 Edit、收藏时间新/旧（缺 at 置后）、Title/Album/Artist 名称排序与同值稳定、无音源置底（`privileges.st < 0`）、同序不发请求、拒绝本地排序/本地库写入路径。
  - 预览 `tools/preview/preview_netease.py` 生成并用 `tools/peek.py` 检查；i18n/assets/consts 检查；聚焦 `TEST=netease/...` 与 `make dev`。
- 不改 `VERSION`、goldens、`docs/history.md`；硬件/真实账号写入不宣称已验证，只在文档记录已知限制。
