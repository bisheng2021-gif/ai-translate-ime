# AI翻译输入法（Android）

> 这是基于 [CyIME](https://github.com/Cyletix/CyIME) 的 **GPL-3.0 修改版**。
> **作者：必胜**
> 它和旧的「译键输入法」（`com.yijian.ime`）是两个独立的应用：
> 本应用使用新的包名 `com.yijian.aitranslate`、新的签名密钥和新的版本号，
> **不会覆盖旧版，也不会覆盖官方 CyIME**。
>
> **当前交付：1.4.9 精简版（versionCode 14）**。在 1.4.8 基础上，按用户要求把屏幕
> 翻译悬浮宠物换成用户提供的**原创「星语小精灵」四姿态图**（待机、眨眼、跳起来、
> 冒爱心）：待机时会眨眼并轻轻摇摆，点一下先播放约 0.95 秒的「跳起来 → 冒爱心」
> 动画，再打开原来的菜单；仍可拖动、不新增权限。图片下方的标题、说明和
> 「豆包AI生成」水印都在裁切范围外，没有进入 APK。之前的全部功能保持不变：
> 继续保留翻译、
> 屏幕翻译与 OCR、双拼三方案、基础中文打字和联想词库，删减上游未使用的功能。

## 主要变化

- 输入法引擎：从旧版自定义拼音引擎改为 **CyIME 的 Rime 引擎**，保留中文全拼、
  双拼（智能ABC/拼音加加/微软）、九键/十四键、模糊音、候选、表情、剪贴板、
  联想词库等基础能力。1.4.0 精简版删除了语音/通话字幕、手写、五笔/仓颉/速成/笔画/
  注音/日语/其它字母语言/英文单词等扩展输入方案、主题背景页面、插件功能、
  额外大词库（tencent/ext），以及不再使用的 `.so` 和资源。
- 保留并适配了此前开发的功能：
  - **底部一键翻译栏**：键盘底部新增旧版译键输入法的布局：左侧「中→英▾」语言对选择，
    右侧橙色「一键翻译」。点一键翻译读取当前输入框里的文字，按设置中的翻译服务和
    源/目标语言翻译后整段替换。支持 17 种源/目标语言和
    Bing/Google/MyMemory/OpenAI 兼容 AI 服务（与旧版设置保持一致）。
    原工具栏里的一个按钮仍保留。
  - **屏幕翻译（无障碍小宠物）**：小宠物默认在所有应用显示（本应用、系统设置和
    System UI 除外）。点一下小宠物会先播放开心动画，再打开一个美化过的菜单，不会直接翻译；菜单里有
    「翻译当前屏幕」「关闭无障碍服务」和「取消」，**小宠物本身不再显示关闭 X**。
    聊天软件读取最新一条可见消息，其他软件读取当前屏幕上的可见文字，自动检测
    源语言并翻译成设置中选择的目标语言。悬浮卡片可复制、收起。
  - **1.3.0 屏幕翻译加速与 OCR 兜底**：多行无障碍文字会合并成较大的请求并并行
    翻译，Bing / Google 的单次分块长度提高；相同内容会在本次运行期间复用翻译缓存，
    打开小宠物菜单时会预热 Bing 会话。无障碍暴露的文字不足时（如部分小说 App
    的正文），会在本机对当前屏幕截图做离线 OCR（Android 11 及以上）；截图不上传，
    只把识别出的文字发送给翻译服务。QQ 阅读（`com.qq.reader`）会优先走这条兜底。
  - **1.3.0 双拼方案精简**：内置双拼方案只保留 **智能ABC双拼、拼音加加、微软双拼**。
    小鹤双拼、首道双拼、自然码从「双拼方案」/「按设备推荐配置」/默认方案/生成任务中移除，
    旧的九键、14 键、停顿纠错、混合词和自建布局变体也会随迁移清理；正在使用旧方案的
    用户会迁到智能ABC双拼。小鹤双拼的 Rime 规则仍作为内部生成模板保留（不再作为
    可选方案出现），因为其余三种双拼的 Rime 规则仍由它派生。`乱序十七` 和用户
    自定义双拼不受影响。
  - **1.4.0 精简版**：保留的翻译、屏幕翻译/OCR、基础中文打字（全拼、三种双拼、
     九键/十四键）、候选、剪贴板和**联想词库**都在。删除/停用：
     语音输入与通话字幕；手写输入；五笔、仓颉、速成、笔画、注音、日语、
     其它字母语言和英文单词等扩展方案；主题与背景页面；插件市场、
     内置插件、插件导入/加载/工具栏入口（`BuildConfig.SLIM_EDITION=true`）。
     同时去掉 `libsherpa-onnx-jni.so`、`libcytranslate.so`、`libcylm.so`、
     `libcyime_cpubench.so`、手写 JNI、
     只给扩展方案用的词库/资源，以及 `tencent`/`ext` 两个额外大词库表。
     `-PslimEdition=true` 才启用上述裁剪，普通构建逻辑保持源码可切换。
  - **1.4.1 屏幕翻译完整度修复**：
    - 用户截图中的原文出现「屏幕翻译 / 无障碍」，说明截图时悬浮菜单仍在 SurfaceFlinger
      上一帧里。`WindowManager.removeView()` 是异步的，之前移除菜单后立即
      `takeScreenshot()` 会把我们自己的全屏菜单盖在书页中间，OCR 只读到页面顶部和
      菜单下方的内容，翻译因此漏掉大段正文。现在会轮询等所有「屏幕翻译」悬浮窗口
      从窗口列表消失，再等约 180 ms 让合成器呈现纯应用画面，才截图。
    - OCR 结果会兜底过滤自己悬浮菜单的标题、提示和按钮文字，避免残影再次混入原文。
    - 非 QQ 阅读页面也放宽了 OCR 回退：无障碍文字少于 200 个字母时先尝试截图识字，
      再用字母更多的结果；QQ 阅读仍按 500 个字母的门槛。
    - 结果卡片原文原先 `maxLines=5`、译文 `maxLines=12`，长文会被直接省略。
      现在原文和译文放进有高度上限的 `ScrollView`，可上下滑动查看全文；复制按钮
      仍复制完整译文。
    - 修复纯黑等深色键盘在浅色系统下的左下角「切换输入法」地球图标对比度问题：
      底部圆角固定键盘的导航区实际由键盘主题绘制，之前却按宿主 `systemDark` 选择图标明暗，
      导致浅色系统 + 纯黑键盘时系统地球为深色，落在黑底上看不见。现在固定键盘（包括底部圆角）
      按键盘文字/背景对比选择系统导航图标；只有浮动、紧凑工具栏、语音收起等真正透明的
      场景才继续跟随宿主明暗。
    - 按用户要求**删除「打字统计」整套功能和代码**：设置首页「智能」里的入口、标题栏
      「今天 N 字」、打字统计页面与分享卡片、设置路由和搜索项、`TypingStats*` /
      `TouchStats*` / `TypingSpeedClock` 统计引擎与数据格式及其测试全部移除；
      键盘上屏、按键、候选、手势和语音里的统计钩子也一并删除。错词反馈不再依赖
      统计模块，保留了自己的轻量「输入方式」标签；随包的性能标注和英文翻译表
      也去掉了打字统计对应条目。
  - **1.4.2 外观默认**：默认键盘主题改为 **iOS 渐变（`transparent_glass`）的浅色模式**，
    不再默认纯黑深色。已有安装中仍停留在旧默认「黑白 + 深色」的用户会自动迁移一次；
    用户主动选过的其他主题和模式保持不变。作者改为 **必胜**。键盘快捷菜单里的
    「玻璃」按钮只改显示文字为「主题」，ID 和行为不变。
  - **1.4.3 艺术字水印**：设置首页 → **外观 → 艺术字水印**新增自定义水印页面。
    输入最多 20 个字的文字后，立即生成一张斜向重复、带主题强调色渐变和描边的
    **艺术字水印**，叠在键盘主题背景之上、所有按键之下；不会挡住按键文字，也不影响
    点击。可随时用「显示艺术字水印」开关保留文字但隐藏水印，或用「透明度」滑块
    （0% 完全透明，100% 最明显，默认 25%）调节浓淡。短文本会平铺成纹理，多字/英文
    会自动缩小以保证完整；设置页顶部的当前主题缩略预览和真实键盘都即时更新，
    无需重启输入法。设置保存在本机，无水印时主题外观保持原样。
  - **1.4.4 水印样式调整**：按用户试用反馈，取消 1.4.3 的多份平铺，只画**一个**超大的
    衬线艺术字；绕键盘中心**逆时针 45°**（左下朝右上）居中排列，字形外接方形的面积
    约占键盘 **70%**（方形/常规比例；特别扁的键盘以能完整放下的最大字号为上限）。
    设置页缩略预览同步放大到更接近真实键盘的比例；文字、显示开关、透明度（默认 25%）
    和持久化行为不变。仍位于键盘背景之上、所有按键之下，不影响打字和点击。
  - **1.4.5 水印可见性与彩色方案**：水印从按键下方移到**键盘最上层**（zIndex 高于
    按键/候选栏/面板），不再被键帽遮住；仍不接收点击，不影响打字。新增 **样式方案**：
    「主题色」以及 6 种彩色方案——**极光霓虹、鎏金、樱花粉、薄荷青、落日、彩虹全息**，
    每种各有浅色/深色键盘用的渐变（浅色用较深宝石色，深色用亮霓虹/粉彩色），可一键切换
    并立即在预览和真实键盘上生效；透明度和开关继续可调。另：设置页预览的候选条示例
    「CyIME 输入法」改为「AI翻译输入法」，相关启用/选择提示也改为 AI翻译输入法；
    彻底删除非官方签名警告的代码、弹框、Toast 与英文翻译，不再提示从官方下载页重装。
  - **1.4.6 工具栏默认简繁按钮**：默认工具栏第 2 格的「文A 一键翻译」改为 **简繁切换**；
    图标按状态显示「简」/「繁」，点击切换 Rime 输出字形（简体/繁体），长按可进
    「繁体输出」设置。`ToolbarButton.DEFAULT_VISIBLE` 同步更新；从 1.4.5 升级且仍为
    旧默认工具栏的安装会自动迁移一次（保留其它默认按钮和顺序），用户自己调整过的
    工具栏不覆盖。一键翻译仍可通过底部翻译栏和「排列」入口使用，没有删除功能。
  - **1.4.7 产品名统一大写**：所有源码、资源字符串、Manifest label、测试和构建注释里的
    产品名的旧小写写法全部替换为 **AI翻译输入法**（`app_name`、`keyboard_name`、
    `ime_service_label`、标题/搜索/无障碍说明/预览示例/英文翻译源均在内）。
    英文翻译里的品牌名也写成 `AI翻译输入法`。旧交付 ZIP 的文件名保持小写原样，
    新交付包统一用 `AI翻译输入法-1.4.7-...` 文件名。
  - **1.4.8 原创红色小精灵**：无障碍屏幕翻译的「译」圆形按钮换成 60dp 的**原创红色
    小精灵「赤焰」**：红色身体、奶油色口鼻/肚皮、金色大眼睛、桃色耳心和**火焰尾巴**；
    不是皮卡丘，也没有使用它的黄色身体、黑耳尖、红脸颊或闪电尾巴等标志性特征。
    它在待机时每隔 4 秒眨一次眼、慢摇尾巴；点一下先做约 0.95 秒的开心跳/歪头/粉色
    爱心动画，播完才打开原来的菜单。依然可以拖动，拖拽会取消动画，不新增权限、
    不联网。动画是程序矢量绘制，不新增位图/Lottie 依赖，悬浮窗移除即停止动画。
  - **1.4.9 星语小精灵**：按用户提供的新图稿，把悬浮宠物换成 **「星语小精灵」**
    四姿态图（待机 / 眨眼 / 开心跳起来 / 冒爱心），使用 512×512 的圆角小卡片
    资源放在 `assets/pet/`。待机继续每 4 秒眨眼一次并轻轻摇摆；点一下仍先播放约
    0.95 秒的开心动画，再打开原来的屏幕翻译菜单。用户原图底部的标题、说明和
    「豆包AI生成」水印在裁切时去掉，四张图只保留宠物画面。仍可拖动，不新增权限，
    不联网；图片显示在 60dp 的无障碍悬浮窗里。
  - 翻译设置：在 CyIME 的 **设置 → AI 翻译 → 翻译与屏幕** 中，可配置翻译服务、
    API、一键翻译语言、屏幕翻译目标语言和小宠物。该页面也是系统无障碍服务
    条目里的设置入口。
- 应用名改为 **AI翻译输入法**，使用新图标和新的启动/输入法标签。
- 交付 APK 为 **ARM64（arm64-v8a）**；最低 Android 9（API 28）。本次 CMake/NDK 的 ABI filter 为 arm64-v8a；上游 Gradle ABI split 仍会生成其他 ABI 产物，本交付只使用 arm64-v8a 包。
- 关闭了上游的“检查更新”；本修改版已删除“非官方安装包/签名警告”的检查、弹框、Toast
  与对应翻译，不再提示用户卸载或从官方下载页重装 CyIME。
- 旧版「译键输入法」源码、APK 和签名均未被改动；本版本的设置数据也不会迁移到旧版
  或从旧版迁移（两者是不同应用）。

## 功能说明

### 安装与启用

1. 安装发布包 `AI翻译输入法-1.4.9-slim-arm64-v8a.apk`（Android 9+，ARM64）。
   如果已经安装了此前的修改版 1.0.0–1.4.8，新包使用同一个包名和同一把签名密钥，可直接覆盖升级。
2. 打开 **AI翻译输入法**，在 **配置选择** 中把「AI翻译输入法」设为当前输入法。
3. 如果原先安装了「译键输入法」或官方 CyIME，它们仍会保留，可同时存在。

### 艺术字水印

1. 打开 **设置 → 外观 → 艺术字水印**。
2. 在「水印文字」里输入自己的文字（最多 20 个字）；输入后缩略预览和实际键盘立即生效。
3. 「显示艺术字水印」可以临时关闭水印而保留文字；「清空文字」会同时关闭水印。
4. 「透明度」滑块支持 0%–100%，默认 25%：数值越低越淡，越高越明显。
5. 「样式方案」可选：**主题色、极光霓虹、鎏金、樱花粉、薄荷青、落日、彩虹全息**，
   每个方案都有浅色/深色两套配色，点击即可在预览和真实键盘上立即切换。
6. 水印只画**一个**超大的 45° 衬线艺术字（居中、左下到右上），不再重复平铺；字形外接
   方形约占键盘七成面积（特别扁的键盘自动以不裁字的最大字号为准）。
7. 水印浮在**键盘最上层**（按键、候选栏和面板之上），不会拦截点击或输入；透明度调低
   后不会影响看清按键。不上传、不联网。

### 一键翻译

- 键盘底部新增翻译栏：左侧是语言对按钮（例如「中 → 英 ▾」），右侧是橙色
  「一键翻译」按钮。点语言对会打开选择面板，可更换源语言和目标语言或点「⇄ 交换」，
  选择立即生效；点「一键翻译」读取当前输入框并替换译文。
- 翻译栏沿用 CyIME 的底栏显示条件：在竖屏、固定键盘且键盘高度足够时显示；
  横屏、悬浮键盘、分屏或高度不足时不显示，此时仍可在「排列」里把「一键翻译」
  加进工具栏或菜单。
- 点按钮后，如果当前还有未上屏的 Rime 组合，会先像空格一样把当前首位组合上屏，
  再读取输入框里的全文（最多 2000 字符），调用翻译服务并整段替换。
- 密码输入框不会翻译；超过 2000 字符会提示分段；翻译期间再次点击会提示正在翻译。
- 翻译服务、API 地址、模型、API Key、一键翻译源语言和目标语言都在
  **设置 → AI 翻译 → 翻译与屏幕** 中配置。
- 默认服务是免费在线（Bing 优先，失败时依次尝试 Google、MyMemory）；默认语言
  简体中文 → 英语。AI 模式使用用户自己的 OpenAI 兼容接口。
- 1.4.0 精简版已移除整个插件系统和插件市场。上面的一键翻译、屏幕翻译是应用内置功能，
  不依赖插件。

### 简繁切换

- 中文全拼、双拼、仓颉、注音布局的默认工具栏第 2 格是 **简繁开关**：关闭时图标为
  「简」，开启时图标为「繁」。点一下立刻切换 Rime 输出字形（简体/繁体），无需进设置。
- 长按该按钮会跳到「繁体输出」设置页；也可以在「排列」里把它移到其它位置或换成
  其它按钮。英文等不输出汉字的布局不显示这个开关。
- 原「文A 一键翻译」快捷键仍完整保留：底部翻译条的「一键翻译」大按钮在可用时显示；
  需要工具栏入口时，在「排列」里把它加回即可。

### 屏幕翻译（无障碍小宠物）

- 在同一个设置页打开「开启无障碍服务」，在系统设置的无障碍里启用
  **AI翻译输入法 · 屏幕翻译**（1.1.0 曾用名「聊天翻译」，组件和权限不变）。
- 在「屏幕翻译（无障碍）」卡片里选择**目标语言**（默认简体中文）。源语言会自动检测：
  Bing / Google 使用服务端的自动检测，AI 使用提示词自动识别，MyMemory 在本地
  检测脚本/常用词后作为备用。目标语言选择后立即保存，不需要改动一键翻译的语言。
- 小宠物默认在所有应用显示（本应用、系统设置和 System UI 除外）；可在设置里的
  「在所有应用显示小宠物」开关关闭，关闭后只在常见聊天软件中显示，方便不想在
  所有页面看到小宠物的用户。
- 悬浮按钮是用户提供的原创「星语小精灵」图稿：待机时会眨眼、轻轻摇摆；点一下先
  播放约 0.95 秒的开心动画（跳起来、冒爱心），动画结束才打开菜单。菜单包含
  「翻译当前屏幕」「关闭无障碍服务」「取消」；拖动小精灵仍和以前一样，不需要时
  无障碍服务可在系统设置里关闭。
  只有选择「翻译当前屏幕」后才会读取当前活动窗口的可见内容；打开或取消菜单
  不会读取，也不会在后台扫描、读取聊天历史或上传屏幕内容。翻译服务与一键翻译
  共用设置。菜单中的「关闭无障碍服务」会立即关闭服务，之后可在系统设置的无障碍里
  重新开启。
- 在微信、QQ、WhatsApp、Telegram、Line、短信等聊天软件中，仍然优先选择当前屏幕里
  最新一条可见消息（优先输入框上方、靠左、靠下的文本），并过滤常见输入栏/按钮文案。
- 在其他软件中，以及聊天软件没有识别到消息时，会改为读取当前屏幕上所有被无障碍
  暴露的可见文字：包括按钮文字、可点击文本和仅有 contentDescription 的节点，
  按从上到下的阅读顺序合并（最多 2000 字符）。这样普通应用页面、记事本、网页等
  只要有可读的文本节点，就可以直接翻译，而不再只识别聊天消息。
- **截图 OCR 兜底（Android 11 及以上）**：如果无障碍文字不足（非阅读类页面通常
  少于 30 个字母；QQ 阅读 `com.qq.reader` 少于 500 个字母），点击「翻译当前屏幕」
  后会在本机截取当前应用窗口，离线运行 PP-OCRv5（独立 `:ocr` 进程），再用识别
  结果翻译。使用截图前会先隐藏小宠物，避免把星语小精灵图案识成正文；截图只在内存/
  私有缓存中处理，不上传，也不会保存到相册。页面若禁止截图或 OCR 仍读不到文字，
  会显示提示。
- **速度优化**：以前每一行文字可能单独发一个网络请求；现在先把多行文字合并到
  约 1000 字符（Bing）/ 1800 字符（Google）的请求里，并把这些请求并行发出。
  `TranslationManager` 增加最多 64 条译文的内存 LRU 缓存（同一服务实例内有效），
  并在线程安全的方式下预热/复用 Bing 会话 token。OCR 结果也走同一套分块并行与
  缓存；普通聊天消息仍保留原来的单条读取和自动语言检测。
- 悬浮卡片显示原文/译文，可复制；点卡片上的「收起」结束查看。
- 无障碍只能读取系统暴露的文本节点：如果界面是图片、视频、游戏、Unity/Flutter
  自绘或没有暴露文字的 Canvas，可能读不到；如果目标语言和原文语言相同，译文也会
  看起来没有变化。遇到读不到时，卡片会给出提示，可换目标语言或向开发者反馈具体
  软件名称/截图。
- Android 13 及以上通过 APK 直接安装时，可能需要在
  系统设置 → 应用 → AI翻译输入法 → 应用信息 → 右上角菜单 中允许「受限设置」，
  才能开启无障碍服务。

## 签名、包名与版本

- 应用名：`AI翻译输入法`
- applicationId：`com.yijian.aitranslate`
- versionName：`1.4.9`（versionCode 14；1.0.0–1.4.8 用户直接覆盖升级）
- 最低 Android：9（API 28）
- 目标 ABI：`arm64-v8a`
- 签名：**1.0.0 起使用的新独立密钥**（与旧版 `com.yijian.ime` 和官方 CyIME 都不同；本次未更换，以便覆盖升级）
  - 证书 SHA-256：
    `29:60:13:AF:76:84:83:B2:4D:73:20:C9:88:9C:69:35:00:26:B4:2D:E4:5E:81:7F:50:80:79:F3:DE:37:79:D7`
  - 密钥和密码另见签名凭据包；不要把 keystore、密码或
    `app/keystore.properties` 提交到公开仓库。
- 本应用不会替换旧版 `com.yijian.ime` 或官方 CyIME `com.cyletix.cyime`。
- 源码 namespace 仍保留为 `com.kingzcheung.xime` 以减少 CyIME 内部类路径改动；
  对外安装身份由 applicationId、应用名和签名决定。

## 构建

需要：

- JDK 17 或更高版本（本构建实际使用了 Gradle 自动获取的 JDK 21 来启动 daemon）
- Android SDK Platform 36、Build-Tools 36.x
- Android NDK `29.0.14206865`
- CMake `3.22.1`
- Gradle 9.5.0
- Git（CyIME 的补丁任务会调用 `git apply`）
- Python 3（OpenCC 数据生成需要，本次用 Python 3.12）

本次交付构建的 CMake/NDK ABI filter 为 `arm64-v8a`。当前 1.4.x 精简版仍内置
PP-OCRv5 模型和 OpenCV（`-PbundleOcr=true`，保证屏幕翻译 OCR 离线可用），同时用
`-PslimEdition=true` 启用精简版资源与入口裁剪。收到源码后构建：

```powershell
# 将 Android SDK 放在 local.properties 或 ANDROID_HOME 中
gradle --no-daemon --no-watch-fs -PslimEdition=true -PbundleOcr=true :app:assembleRelease
```

说明：

- 源码包不含 `app/src/main/jni/boost`（CyIME 的 CMake 会在首次配置时联网下载
  Boost 1.89.0）和 `app/src/main/jni/onnxruntime`（Gradle 的 `downloadOnnx` 会重新下载
  ONNX Runtime AAR 并部署头文件/库）；本机为绕过受限沙箱曾预先放置 Boost 目录。
- 源码包中的 Rime 及其依赖已经处于补丁后的状态；补丁文件仍在 `patches/` 与
  `app/src/main/jni/cmake/` 中，便于审计和重建。在 Windows 上请确保 `git apply`
  实际在子模块目录内运行（本机为每个子模块初始化了独立 Git 仓库）。
- 本环境在 Windows 受限沙箱中运行 Ninja/CMake 时，子进程管道会被拦截并卡死。
  如遇到 CMake 停在 “Detecting C compiler ABI info”，请在可创建子进程的正常权限
  终端下运行构建（本构建最终在完整权限下验证）。
- 本构建使用阿里云 Maven 镜像作为优先仓库（`settings.gradle.kts`），官方仓库仍
  保留作为回退。
- 上游 `prepareOfflineTranslateLibraries` 期望的
  `libcytranslate-fbc91728-arm64-v8a.so` 资产在 GitHub/ModelScope 返回 404。
  本分支改用官方 CyIME 1.16.11 APK 内的 arm64 `libcytranslate.so`（SHA-256
  `a95f931495a5e87e5af29b04b7fbee09ce7fce2231c5c1e86c2363b3a99eb252`），
  放在 `.codex-artifacts/offline-translate/libs/arm64-v8a/`。该库与当前
  `tools/offline_translate` 的三个 JNI 入口一致；这是与上游的已知构建差异。

## 许可与署名

- 本修改版作者：**必胜**。
- 本修改版基于 CyIME（作者 Cyletix / 原 Xime 项目），遵循 **GPL-3.0**；
  完整源码随发布一并提供。
- 上游和第三方许可证、贡献者名单保留在源码、`LICENSE`、`app/src/main/assets/NOTICE.txt`
  和 `README.CyIME.md` 等处。
- 本应用不是官方 CyIME 或 Xime；未获得其官方签名、发布渠道或商标授权。
- 新增的翻译设置、一键翻译、屏幕翻译代码同样在本 GPL-3.0 分支中公开。

## 验证情况

### 1.4.9 精简版（当前交付）

- 2026-12-26 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 124 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.9-slim-arm64-v8a.apk`，交付时改名为
  `AI翻译输入法-1.4.9-slim-arm64-v8a.apk`，大小 **87,476,552 字节**
  （比 1.4.8 增加 869,799 字节；新增四张 512×512 宠物图）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.9`（code 14）、
  application label 为 **`AI翻译输入法`**、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.8 相同；可覆盖升级 1.0.0–1.4.8。
- 宠物资源为 `assets/pet/star_idle.png`、`star_blink.png`、`star_jump.png`、
  `star_hearts.png` 四张 512×512 圆角图，来自用户提供图稿；图片下方的标题、说明和
  「豆包AI生成」水印在裁切时去掉，未进入 APK。四张图只保留「星语小精灵」宠物画面。
- `StarPetRenderTest` 5 项替换原来的 `EmberPetRenderTest`：四张图载入和 512×512
  透明度、蓝色/粉色细节与描边、待机/眨眼/跳起来/冒爱心帧确实不同、4 秒周期眨眼、
  点击动画约 0.95 秒后只回调一次。加原有 119 项，共 124 项全部通过。
- 用 Robolectric 渲染了待机、眨眼、开心跳起来、冒爱心四个 512px 帧并检查：与用户
  提供的图稿姿态一致，圆角完整，爱心/星星没有被裁掉，没有标题、说明或水印文字。
  该电脑渲染只作造型检查，不等同于真机动画流畅度。
- 没有新增权限或第三方依赖；动画只在悬浮窗显示期间运行，移除即停；拖动会取消
  尚未播完的点击动画，不会误弹菜单。旧 `EmberPetView` 已删除，APK DEX 已确认只含
  `StarPetView`，不含旧 `EmberPet` 类。
- 当前环境没有 Android 真机/模拟器，星语小精灵在真实聊天界面里的 60dp 观感、
  点击动画到菜单打开的节奏还需要安装后确认。

### 1.4.8 精简版（历史）

- 2026-12-26 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 124 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.8-slim-arm64-v8a.apk`，交付时改名为
  `AI翻译输入法-1.4.8-slim-arm64-v8a.apk`，大小 **86,606,753 字节**
  （比 1.4.7 增加 4,683 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.8`（code 13）、
  application label 为 **`AI翻译输入法`**、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.7 相同；可覆盖升级 1.0.0–1.4.7。
- 新增 `EmberPetRenderTest` 5 项：实际绘制出的红色身体/奶油色口鼻/深色描边、
  眨眼帧与开心帧不同、开心帧出现粉橙爱心、4 秒待机周期里的短暂眨眼、点击动画
  约 0.95 秒后只回调一次。加原有 119 项，共 124 项全部通过。
- 用 Robolectric 实际渲染并逐帧检查了待机、眨眼、开心 25%/50%/75% 五帧：红色小精灵
  的耳朵、尾巴、爱心都留在 60dp 悬浮窗内（没有裁切），眼睛会闭合，开心帧有跳跃、
  歪头和大笑。该电脑渲染只作布局/造型检查，不等同于真机动画流畅度。
- 没有新增权限或第三方依赖；动画只在悬浮窗显示期间运行，移除即停；拖动会取消
  尚未播完的点击动画，不会误弹菜单。
- 当前环境没有 Android 真机/模拟器，小精灵在真实聊天界面里的 60dp 观感、点击动画
  到菜单打开的节奏还需要安装后确认。

### 1.4.7 精简版（历史）

- 2026-12-26 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 119 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.7-slim-arm64-v8a.apk`，交付时按新品牌名改名为
  `AI翻译输入法-1.4.7-slim-arm64-v8a.apk`，大小 **86,602,070 字节**
  （比 1.4.6 少 19 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.7`（code 12）、
  application label 为 **`AI翻译输入法`**、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.6 相同；可覆盖升级 1.0.0–1.4.6。
- 源码、资源、Manifest、测试与构建注释中的旧小写产品名已全部替换为大写
  **AI翻译输入法**；APK 内所有条目都搜索不到旧小写写法，`AI翻译输入法` 出现在
  DEX/资源中。搜索页、关于页、预览候选条、屏幕翻译无障碍服务名和英文翻译源也已统一。
- 119 项测试与 1.4.6 相同（没有删除功能或更改测试断言）；水印、7 种配色、简繁
  默认按钮和移除官方签名警告的改动全部保留。
- 当前环境没有 Android 真机/模拟器，系统设置里显示的新大写名称和 App 名字的实际
  呈现还需要安装 APK 后确认。

### 1.4.6 精简版（历史）

- 2026-12-26 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 119 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.6-slim-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.4.6-slim-arm64-v8a.apk`，大小 **86,602,089 字节**
  （比 1.4.5 增加 23 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.6`（code 11）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.5 相同；可覆盖升级 1.0.0–1.4.5。
- 新默认工具栏已确认是 `schema, traditional, emoji, edit, clipboard`（原来是第 2 格
  `one_click_translate`）；新增 `TraditionalToolbarDefaultTest` 3 项，验证默认顺序、
  旧默认工具栏的一次迁移和自定义排列不被改动。加上原有 116 项，共 119 项全部通过。
- 未删除一键翻译：底部翻译栏仍在，工具栏/菜单可在「排列」里把「一键翻译」加回。
  水印、7 种配色、预览中的「AI翻译输入法」以及移除官方签名警告的改动均保留。
- 当前环境没有 Android 真机/模拟器，简繁按钮在实际输入法里的显示与切换效果
  还需要安装 APK 后确认。

### 1.4.5 精简版（历史）

- 2026-12-26 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 116 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.5-slim-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.4.5-slim-arm64-v8a.apk`，大小 **86,602,066 字节**
  （比 1.4.4 增加 3,879 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.5`（code 10）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.4 相同；可覆盖升级 1.0.0–1.4.4。
- 定向测试 116 项 = 1.4.4 的 114 项 + `KeyboardWatermarkTest` 新增「配色方案保存回读、
  未知值回落主题色」1 项 + `KeyboardWatermarkRenderTest` 新增「6 种彩色方案都有独立渐变、
  均能绘出可见像素」1 项；`KeyboardWatermarkTest` 6 项、`KeyboardWatermarkRenderTest` 6 项。
  已从源码和测试中删除 `InstallIntegrity` 检查、警告对话框与 `InstallIntegrityTest`。
- 用 Robolectric 渲染了设置页：缩略预览显示 **7 个配色方案**的选择格，选中「极光霓虹」
  时水印确实画在按键上方（不再被键帽挡住），候选条示例为「AI翻译输入法」；该电脑渲染
  只作布局检查，不等同于真机。
- Release DEX 检查：旧的「CyIME 不是官方安装包…」与「非官方安装包」提示字符串已不存在；
  `keyboard_watermark_style` 设置键和「极光霓虹」等新标签存在。
- 另：`SettingsSearchTest` / `SettingsSearchCoverageTest` 中 3 项此前就存在的
  设置搜索索引一致性失败与本次改动无关，未计入上面的 116 项。
- 当前环境没有 Android 真机/模拟器，真机上的水印覆盖、按键可读性与 7 种配色观感
  还需要安装 APK 后确认。

### 1.4.4 精简版（历史）

- 2026-12-26 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 114 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.4-slim-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.4.4-slim-arm64-v8a.apk`，大小 **86,598,187 字节**
  （比 1.4.3 增加 1,043 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.4`（code 9）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.3 相同；可覆盖升级 1.0.0–1.4.3。
- `KeyboardWatermarkRenderTest` 扩到 5 项：新增「600×600 方形键盘上单个 45° 大字的
  旋转后外接框面积约为 70%、极扁键盘用能完整放下的最大字号、只画一个『一』字的
  45° 像素连通块为 1」等回归断言；原本 3 项也保留。加上原有 109 项（含
  `KeyboardWatermarkTest` 5 项与 `UiTranslationsTest` 11 项），共 114 项全部通过。
- 用 Robolectric 实际渲染方形 600×600 的浅/深色水印图检查：文字是**一个**超大的
  衬线渐变描边字，中心旋转约 -45°（左下到右上），没有平铺重复；设置页缩略预览
  同步改成 280dp 高，更像真实键盘。电脑渲染只作视觉检查，不等同于真机。
- DEX 已确认 `keyboard_watermark_opacity` 设置键与「艺术字水印」标题存在。
- 另：`SettingsSearchTest` / `SettingsSearchCoverageTest` 中 3 项此前就存在的
  设置搜索索引一致性失败与本次水印调整无关，未计入上面的 114 项。
- 当前环境没有 Android 真机/模拟器，真机上的字体、七成面积的视觉比例和实际
  倾斜位置还需要安装 APK 后确认。

### 1.4.3 精简版（历史）

- 2026-12-26 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 112 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.3-slim-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.4.3-slim-arm64-v8a.apk`，大小 **86,597,144 字节**
  （比 1.4.2 增加 18,452 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.3`（code 8）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.2 相同；可覆盖升级 1.0.0–1.4.2。
- 新增 `KeyboardWatermarkTest` 5 项（默认值、换行与长度归一化、保存回读与透明度范围、
  开关/透明度生效条件、设置搜索入口）；新增 `KeyboardWatermarkRenderTest` 3 项
  （实际绘制出像素、透明度为 0 时不出图、较高透明度累计 alpha 更大、长文字仍可绘制）；
  并重跑 `UiTranslationsTest` 11 项。加上 1.4.2 的 93 项，共 112 项全部通过。
- 用 Robolectric 实际渲染了设置页缩略预览（默认「iOS 渐变」浅色主题、文字「平安喜乐」、
  透明度 25%、输入框/开关/滑块）检查布局：水印位于按键下方、在背景上可见；
  该电脑渲染只作布局检查，不等同于真机显示。
- Release DEX 已确认 `keyboard_watermark_opacity` 设置键和「艺术字水印」标题存在。
- 另：`SettingsSearchTest` / `SettingsSearchCoverageTest` 中有 3 项此前就存在的
  设置搜索索引一致性失败（涉及旧更新项/开源仓库锚点/折叠时长条目）；本次水印页自身的
  搜索测试通过，这 3 项未计入上面的 112 项定向测试。
- 当前环境没有 Android 真机/模拟器，实际的小米/OPPO 等键盘上的字体、缩略预览、
  在背景/按键间的可见度和各主题适配还需要安装 APK 后目测确认。

### 1.4.2 精简版（历史）

- 2026-12-18 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 93 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.2-slim-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.4.2-slim-arm64-v8a.apk`，大小 **86,578,692 字节**
  （比 1.4.1 增加 153 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.2`（code 7）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.1 相同；可覆盖升级 1.0.0–1.4.1。
- APK 内的 `assets/xime.yaml` 已确认：`style.color_scheme.light: transparent_glass`、
  `style.dark_mode: 0`。DEX 内已确认存在「作者：必胜」和新的「主题」标签，不再存在
  「作者：黄浦」。
- 定向测试 93 项：1.4.1 的 84 项，加 `LightThemeDefaultTest` 3 项（新装默认浅色
  iOS 渐变、旧默认「黑白 + 深色」迁移、用户自选主题/模式保留）和
  `MonetThemeTest` 6 项；0 失败。
- 当前环境没有 Android 真机/模拟器，默认主题在真机上的实际呈现、旧默认的升级迁移
  和快捷菜单「玻璃 → 主题」显示还需要安装后确认。

### 1.4.1 精简版（历史）

- 2026-12-18 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 84 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.1-slim-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.4.1-slim-arm64-v8a.apk`，大小 **86,578,539 字节**。
  相比 1.4.0 的 86,637,320 字节减少 58,781 字节（删除打字统计代码与资源后的净变化）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.1`（code 6）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.4.0 相同；可覆盖升级 1.0.0–1.4.0。
- 定向测试 84 项：`TypoCaptureTest` 13、`TypoReportJsonTest` 3、
  `LayoutCheckGuardTest` 2、`PerformanceCostsTest` 24、`RetiredDoublePinyinTest` 3、
  `RetiredPluginsTest` 4、`SlimEditionTest` 3、`KeyboardBottomRowGeometryTest` 6、
  `KeyboardPanelShapeTest` 3、`ChatMessageSelectorTest` 9、`LanguageDetectorTest` 2、
  `ScreenTextSelectorTest` 8、`TranslationChunkerTest` 4；0 失败。
  `ScreenTextSelectorTest` 新增了“OCR 结果中出现自己悬浮菜单标题/按钮时必须剔除，
  但保留书页正文”的回归测试；`KeyboardPanelShapeTest` 验证固定键盘按自身文字
  对比度选择系统导航图标，透明场景才跟随宿主明暗；`LayoutCheckGuardTest` 和
  `PerformanceCostsTest` 确认删除打字统计后性能表/代码基线仍然一致。
- 1.4.1 的 APK 仍保留 PP-OCRv5 模型、OpenCV、`librime`、联想词库等全部精简版保留项，
  并仍不含插件市场/内置插件包、语音/手写资源、扩展方案和 `tencent`/`ext` 大词库。
- 当前环境没有 Android 真机/模拟器，以上为编译、打包、签名、APK/JVM 测试结果；
  截图 OCR 的菜单残留时序和深色键盘的地球图标对比度需要在真机上复测确认。

### 1.4.0 精简版（历史）

- 2026-12-18 本机使用 `-PslimEdition=true -PbundleOcr=true` 构建
  `:app:assembleRelease`，并运行 34 项定向单元测试，全部通过（0 失败、0 跳过）。
- 产物为 `CyIME-1.4.0-slim-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.4.0-slim-arm64-v8a.apk`，大小 **86,637,320 字节**。
  比 1.3.0 的 115,212,877 字节减少 **28,575,557 字节（约 24.8%）**；
  比 1.2.0 的 84,365,218 字节多 2.27 MB，差值是保留离线 OCR 模型和 OpenCV 所致。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.4.0`（code 5）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`；v2 签名通过，
  证书 SHA-256 与 1.3.0 相同；可覆盖升级 1.0.0–1.3.0。
- APK 内容检查：`assets/ocr/ppocr-v5`、`libopencv_java4.so`、`libonnxruntime.so`、
  `librime_jni.so`、`assets/association/` 均保留。已确认不存在：
  `assets/plugin-market/`、`assets/builtin-plugins/`、`assets/speech/`、`assets/handwriting/`、
  `assets/rime_japanese/`、`assets/rime_letters/`、`assets/katex/`；
  五笔/老式全拼/仓颉/速成/笔画/注音/英文单词等方案文件、`tencent`/`ext` 大词库、
  `libsherpa-onnx-jni.so`、`libcytranslate.so`、`libcylm.so`、`libcyime_cpubench.so`、
  `libhandwriting_jni.so` 也不在包中。
- 合并后的 manifest 已不含任何 `Caption*` / `CallCaptionService` 组件；
  `rime_ice.dict.yaml` 的导入词表已去掉 `cn_dicts/ext`、`cn_dicts/tencent`；
  `assets/themes` 的 77 KB 默认背景资源保留，以免已有用户的当前主题背景失效。
- 插件运行时已关闭：精简版启动时不安装、不加载插件，`PluginManager.getAllInstallPlugins()`
  返回空列表；插件市场、内置插件资源、插件导入（`.xipk`）、插件设置和搜索入口均不生效。
  为降低改动风险，plugin-core 的基础类仍编译在 DEX 中，但不是可用功能。
- 定向测试 34 项：`LanguageDetectorTest` 2、`ChatMessageSelectorTest` 9、
  `ScreenTextSelectorTest` 7、`TranslationChunkerTest` 4、
  `KeyboardBottomRowGeometryTest` 6、`RetiredDoublePinyinTest` 3、`SlimEditionTest` 3；
  0 失败。`SlimEditionTest` 验证精简版只保留中英文、移除的方案不会进入启用列表、
  语音/手写/字幕/插件工具栏按钮被过滤。
- 当前环境没有 Android 真机/模拟器，以上是编译、打包、签名、APK 内容与 JVM 定向测试结果；
  没有在真机上验收 1.4.0 的键盘启动、打字、翻译、OCR 或升级迁移。

### 1.3.0（历史）

- 2026-12-17 本机运行 `gradle ... -PbundleOcr=true :app:assembleRelease` 成功
  （94 个任务），产物为 `CyIME-1.3.0-arm64-v8a.apk`，交付时改名为
  `ai翻译输入法-1.3.0-arm64-v8a.apk`（115,212,877 字节）。
- APK 已由 `apksigner` 验证：包名 `com.yijian.aitranslate`、版本 `1.3.0`（code 4）、
  application label `AI翻译输入法`、native-code 仅 `arm64-v8a`，使用 1.0.0 起的同一把新
  证书的 v2 签名（v1 未启用）；证书 SHA-256 与下方一致。
- 合并后的 manifest 包含 `com.yijian.aitranslate.AiTranslateSettingsActivity` 和
  `com.yijian.aitranslate.ChatTranslationAccessibilityService`；小宠物点击菜单、
  「翻译当前屏幕」/「关闭无障碍服务」、非聊天应用的屏幕文字读取和聊天消息回退
  均已编译进 release APK。APK 内已确认包含 PP-OCRv5 模型（`assets/ocr/ppocr-v5`）和
  `lib/arm64-v8a/libopencv_java4.so`；服务配置声明了 `canTakeScreenshot`。
- 相关定向单元测试通过（`gradle :app:testDebugUnitTest` 指定以下测试类）：
  - `LanguageDetectorTest`：2 项
  - `ChatMessageSelectorTest`：9 项
  - `ScreenTextSelectorTest`：7 项
  - `TranslationChunkerTest`：4 项
  - `KeyboardBottomRowGeometryTest`：6 项
  - `RetiredDoublePinyinTest`：3 项
  - 共 31 项，0 失败（这是本次针对改动定向运行的测试，不代表完整历史测试清单）。
- **当前环境没有可用的 Android 真机**（`adb devices` 为空），所以小宠物菜单的
  实际显示、点击菜单后的翻译、截图 OCR、跨应用读取及实际翻译服务请求尚未在
  1.3.0 下真机验收；QQ 阅读/其它 App 是否能读到文字还取决于其无障碍暴露和截图限制。
- 双拼方案精简后，`DoublePinyinScheme.BUILTINS` 只含智能ABC、拼音加加、微软；
  小鹤、首道、自然码的旧按键数据对象仍被部分历史测试引用，因此代码中保留定义，
  但不再注册为可选方案，也不会再生成/服务它们的方案文件；旧设置会由
  `DoublePinyinSchemes.retireRemovedSchemes` 清理并迁移到智能ABC。
- 旧版功能的需求来源见旧版源码；本分支的界面、引擎和设置页已由 CyIME 取代。
- 旧的 `YiJianIME-1.2.0.apk`（7,170,523 字节）/ `com.yijian.ime` 未被修改或覆盖。
- 1.0.0–1.2.0 的 APK、源码和签名资料仍保留在交付目录，未覆盖；1.3.0 与它们共用
  同一把签名证书，可直接覆盖升级。
- 本次交付 APK 的 SHA-256：
  `bae8744222228799c0df6ccce011bf14a634477fc1b8e260d0c872ebc1dd02da`。
