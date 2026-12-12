<p align="center">
  <img src="../src/app/app.ico" width="64" alt="VoxType icon" />
</p>

<h1 align="center">VoxType</h1>

<p align="center">
  <strong>Local voice input for Windows. Press, speak, paste.</strong><br/>
  Windows 11 本地语音输入工具 — 按住说话，松开粘贴，无需云端
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows%2011-blue?logo=windows" alt="Platform" />
  <img src="https://img.shields.io/github/license/melody0709/VoxType" alt="License" />
  <img src="https://img.shields.io/github/v/release/melody0709/VoxType" alt="Release" />
  <img src="https://img.shields.io/badge/CPU-only-green" alt="CPU Only" />
</p>

<p align="center">
  当前版本：<code>v0.13.5</code> &nbsp;|&nbsp; 🇬🇧 <a href="../README.md">English</a>
</p>

https://github.com/user-attachments/assets/36243dc2-cfc8-41fb-b0cf-6e558f02cd5e

---

## Highlights

- **按住即说** — 默认 CapsLock 长按录音，松开自动粘贴到当前窗口；短按照常切换大小写
- **本地优先** — C++ 直接调用 sherpa-onnx，无需 Python；云端 ASR / LLM 供应商均为显式可选
- **实时 HUD** — 录音时底部显示悬浮胶囊窗，5 根音量条随声音跳动
- **双 VAD 可选** — Silero VAD（轻量）/ FireRed VAD（高精度 F1 97.57），智能跳过静音
- **LLM 纠错（可选）** — 支持 DeepSeek / OpenRouter / SiliconFlow 等多供应商，一键配置
- **Cloud ASR（可选）** — 支持火山引擎（豆包）、百度智能云、Qwen ASR（含 Audio 3.1 流式/消息/批量、Audio 3.0 与经典实时）、小米 MiMo ASR、Microsoft MAI Transcribe 2（OpenRouter / Azure）、实验性豆包输入法 ASR，以及逆向还原的千问输入法（`qwen_free`，需本机已安装千问 IME），并支持可选 fallback ASR

## Quick Start

### 技术文档与模型更新演进中心

各厂商云端 ASR、LLM 纠错、私有协议逆向与模型持续更新技术指南，请参阅：
- [VoxType 技术文档导航中心 (Documentation Hub)](INDEX.md)
  - [小米 MiMo 技术专区 (ASR 2.5 / LLM 2.6 Flash 思考参数控制)](mimo/README.md)
  - [阿里通义千问专区 (Audio 3.0 流式/批量 ASR / 独立运行时)](qwen/README.md)
  - [火山引擎豆包大模型专区 (SeedASR / BigASR / 二进制分帧)](volcengine/README.md)
  - [百度智能云专区 (DevPID 语种矩阵 / 容错重试)](baidu/README.md)

### Qwen IME (Free) 独立运行时指南

需要先安装千问输入法初始化本机 UTDID，再迁移私有运行时并卸载千问时，请参阅：

[Qwen IME (Free) 独立运行时指南](qwen/qwen_free_standalone_runtime_guide_zh.md)

### 1. 下载模型

```powershell
.\download_models.ps1
```

交互式菜单选择模型，自动下载并解压到 `models/` 目录（约 3GB 磁盘空间）。

> Silero VAD 和 FireRed VAD 已内置，无需下载。

### 2. 构建

```powershell
.\build.bat
```

需要 Visual Studio 2022（C++ 桌面开发工作负载）和 PowerShell 7（`pwsh` 在 PATH 中）。

运行离线回归测试（Qwen 协议、LLM 请求/响应策略、诊断 WAV、指标、隐私和留存、音频重采样，以及私有窗口站中的剪贴板回滚；不需要网络或麦克风）：

```powershell
.\build.bat --test
```

### 3. 运行

```powershell
.\build\run\x64-release\VoxType.exe
```

右键托盘图标打开 Settings，按住快捷键开始录音，松开后识别并粘贴。

---

<details open>
<summary><strong>⚙️ Settings 说明</strong></summary>

**General & Input tab**（常规与输入）
- `Browser integration` — 用 `Pair / Refresh` 准备配对，加载 2.0 配套扩展，点击扩展图标并选择 `Pair with VoxType`，每个浏览器配置只需配对一次。日常连接改走经过认证的本机 WebSocket，仅保留一个 VoxType 常驻进程；短暂配对 host 自动退出。Chrome/Edge 分别显示已连接、已配对离线或未配对；`Unpair all` 撤销凭据。[安装与回滚指南](../extensions/browser-bridge/README.md)。本轮已实测 Chrome，Edge 与多配置仍待验收。
- `Hold hotkey` — 点击输入框后按快捷键录入
  - `Esc` 取消本次录入，`Backspace/Delete` 清空快捷键
  - 默认 CapsLock：短按切换大小写，长按（默认 200ms）触发语音输入
  - `Long-press ms` — 热键框右侧的 CapsLock 长按阈值（毫秒，默认 `200`，钳制 `50`–`2000`）；更短的按键仍按短按切换大小写
  - Settings 打开期间录音热键保持可用（可直接按住现场试听）；仅当本输入框持有焦点时监听器才挂起
- `Partial result` — 说话期间的实时打字机预览，对全部流式后端（Local / 千问 / 火山 / 豆包 IME / 千问 IME 免 Key）统一生效
- **快速粘贴 + 剪贴板历史**（默认勾选）。勾选后，走剪贴板的转写可进入 Win+V。取消勾选后，VoxType 将粘贴用的文本排除在 Windows 剪贴板历史之外，并在支持保护模式的窗口中恢复原剪贴板。
  - **scrcpy** 在取消勾选时也能直接粘贴中文，普通会话走 Ctrl+V。VoxType 将临时写入排除在 Win+V 之外，粘贴后恢复原剪贴板。scrcpy 随后单独回传的手机剪贴板仍可能进入历史。需要单向粘贴时，可用 `--no-clipboard-autosync --shortcut-mod=lalt` 启动，VoxType 会发送左 Alt+V。开启 `--legacy-paste` 时，中文等非 ASCII 转写会走找回路径。[scrcpy 剪贴板说明](https://github.com/Genymobile/scrcpy/blob/v3.3.4/doc/control.md#copy-paste)
- `Start VoxType when I sign in to Windows` — 写入当前用户的开机启动项，默认关闭；移动 Portable 目录后保存会自动修正记录的可执行文件路径

**Speech Engine tab**（语音识别引擎：唯一识别配置入口）
- `ASR Backend` — 选择 `Local (sherpa-onnx)` / `Volcano Engine` / `Baidu Cloud` / `Qwen ASR` / `MiMo ASR` / `Doubao IME (Free)` / `Qwen IME (Free)`
- `Fallback` — 可选备用 ASR 后端：`Local` / `Baidu Cloud` / `Qwen ASR` / `MiMo ASR` / `Doubao IME (Free)` / `Qwen IME (Free)`。默认 ASR 后端出现 timeout、网络错误、鉴权/配置错误或模型加载错误等运行类失败时，会用同一段原始 PCM 自动重试 fallback；`Too short` 和 `No speech detected` 不触发 fallback。
- 选中哪个引擎，就在这两个下拉框下方**就地展示**它的配置面板，各自的 `[Test Connection]` 就在同一面板内，无需跨标签页找密钥。
- **Local (sherpa-onnx)** 配置：
  - `ASR model` — 语音识别模型：
    - `FireRedASR2 CTC` — 速度快，适合日常输入
    - `FireRedASR2 AED` — 质量更好，长句更准
    - `SenseVoiceSmall` — 轻量模型，适合低资源机器
  - `Model folder` — 模型文件存放目录
  - `Threads` — 推理线程数，`auto` 自动使用 CPU 核心数（上限 8）
  - `Punctuation` — 本地离线标点模型：
    - `Auto punctuate` — 本地 CT-Transformer 自动补标点（无需网络），存储为 `auto`
    - `ITN only` — 仅逆文本规范化，存储为 `itn`
    - `Disabled` — 输出 ASR 原文，不加载标点模型，存储为 `none`
    - 历史值 `punct` / `llm` 会原样显示并原样保存，不再被静默改写。

**LLM tab**
- `Enable LLM Refinement` — 大模型纠错与润色总开关，未开启时下方配置置灰禁用
- `Provider` — 供应商下拉框，内置 DeepSeek（`deepseek-v4-flash`）、OpenRouter（`qwen/qwen3.5-9b`）和 SiliconFlow（`Qwen/Qwen3.6-35B-A3B`）预设，选择后自动填充下方字段
- `API Base URL` — 供应商 API 地址（预设自动填入）
- `API Key` — API 密钥，使用 DPAPI 加密存储到本地配置
- `Model` — 模型名称（如 `deepseek-v4-flash`）
- `Extra Params` — 合并到请求体的附加 JSON 对象字段，最外层花括号可省略。内容按供应商分别保存；合并后 JSON 无效时会在联网前直接报错
- 旧配置中的供应商存储即使已损坏，Save 也会原样保留，不会重置后静默删除其他供应商条目。
- `[+]` / `[−]` — 添加/删除自定义供应商（预设不可删除）
- `Prompt` — 预设下拉选择（`Basic Fix`、`Deep Fix`、`Polish`、`Custom`）+ `[Manage...]` 二级弹窗管理按钮。点击呼出专属大尺寸提示词管理窗口，包含多行编辑、预设说明与重置按钮
- `Test Connection` — 使用与真实纠错相同的供应商参数发起测试，结果在下方 Status 区域显示
- `Log refine before/after` 与 `Open Log Folder` — 开启后将识别原文和润色后文本追加写入 `llm_refine_YYYYMMDD.log`；右侧按钮可一键在资源管理器中直接打开日志目录

**Vocabulary tab**
- 通用词汇表，与千问及火山引擎共享热词
- `Edit in External Editor` — 在系统默认文本编辑器中打开 `vocabulary.json`
- `Reload from File` — 从文件重新载入词汇表
- `Format JSON` — 格式化与美化 JSON 文本
- `Open Folder` — 在资源管理器中打开 `vocabulary.json` 所在的文件夹

**Speech Engine tab — 云端后端**
- 云端后端在 `Speech Engine` 标签页被选为 `ASR Backend` 后就地展示配置面板，`Test Connection` 与其测试的凭据同处一个面板
- **Baidu Cloud**：`API Key` / `Secret Key`（DPAPI 加密）+ `Language Model`（普通话/英语/粤语/四川话）+ `Test Connection`
- **Volcano Engine (Doubao)**：`API Key`（DPAPI 加密）+ `ASR Mode` + `Model Version` + `Language` + `[Advanced...]` + `Test Connection`
  - ASR Mode：`bigmodel_nostream`（推荐，准确率最高）/ `bigmodel_async`（最佳延迟）/ `bigmodel`（实时部分结果）
  - Model Version：`Seed-ASR 2.0 (duration)` / `Seed-ASR 2.0 (concurrent)` / `BigASR 1.0 (duration)` / `BigASR 1.0 (concurrent)`
  - `[Advanced...]`（810×800）集中收纳低频微调：自学习平台的热词 ID/Name 与替换词表 ID/Name、`Enable history context` 与历史轮数、`end_window_size`、`force_to_speech_time`、`enable_ddc` / `enable_nonstream` / `enable_poi_fc` / `enable_music_fc` 协议开关，以及扩展参数 JSON 编辑器
  - Use focused input field text as context — 桌面应用通过 Windows 无障碍接口读取焦点输入框，支持的浏览器通过配套扩展读取。输入框文本优先于历史。
  - Reuse common vocabulary (vocabulary.json) — 复用 `Vocabulary` 标签页的通用热词表
- **Qwen ASR (DashScope)**：`API Key`（DPAPI 加密）+ `Base URL` + `Model` + `Language` + `Chunk ms` + `Test Connection`
  - 新安装默认模型：`qwen-audio-3.1-asr-flash-message`；已有配置保持原模型
  - Audio 3 默认使用已配置的北京 Workspace 域名，不提供地域选择项
  - Audio 3 双工档位（`qwen-audio-3.1-asr-flash-streaming`、`qwen-audio-3.1-asr-flash-message`）在录音期间显示 partial；`qwen-audio-3.1-asr-flash` / `qwen-audio-3.0-asr-flash` 松开后提交完整 WAV，只返回 final
  - 按代次门控的参数集中在 `[Advanced...]`：3.1 档位可见 `VAD model`（近/远场）与 `Keep dialect`，`Filler-word removal / polish` 仅对 `qwen-audio-3.1-asr-flash-message` 开放；`Keep dialect` 与 `Filler-word removal / polish` 出厂默认开启。不匹配的模型上控件自动禁用
  - Turn detection 固定为 Manual，匹配按住说话/松开上屏的输入法场景；Server VAD 设置已隐藏
- **MiMo ASR (Xiaomi)**：`API Key`（DPAPI 加密）+ `Base URL` + `Model` + `Language` + `Test Connection`
  - 默认 Base URL：`https://token-plan-ams.xiaomimimo.com/v1`
  - 默认模型：`mimo-v2.5-asr`；音频会封装为 WAV 后通过 `/chat/completions` 上传
- **Microsoft MAI Transcribe 2**：API 通道可选 `OpenRouter` 或 `Azure Speech API`，两套凭据分别使用 DPAPI 加密保存；支持 Auto/中文/英文/粤语和当前通道连接测试。OpenRouter 固定使用 `microsoft/mai-transcribe-2`，Azure Fast Transcription 固定使用 `MAI-Transcribe-2`。两条链路均在松开按键后上传完整 WAV，只返回 final，不支持 partial。
- **Doubao IME (Free)**：无 API Key 输入框。实验 provider 会注册豆包输入法风格设备，保存 device id/cdid 和 DPAPI 加密 token，将 PCM 编码为 Opus，并使用非官方 `frontier-audio-ime-ws.doubao.com` WebSocket 协议；可用性、额度和服务条款不做保证。
  - Doubao IME 绕过本地 VAD，依赖输入法服务自己的分段；一次热键按住期间的 partial HUD 和 final 文本会跨云端分段累计，长录音松手后按合并后的整段结果上屏。作为 Fallback 使用时，Doubao IME 会用同一段原始 PCM 发起 recorded request，并把刷新后的凭据写回配置。
  - Qwen、千问 IME Free、火山引擎和 Doubao IME 的 streaming partial HUD 统一为仅影响显示的清屏模式：三行正文内实时显示，超过后清空前文并从当前最后一句重新开始；新页继续累积到再次超过三行，最终上屏文本仍保持完整。
  - 诊断 probe：运行 `.\tools\doubao_ime_probe.bat` 可编译独立控制台探针，默认复用保存的豆包输入法凭据，执行 live protocol 检查；仓库中存在测试 WAV 时会额外做真实语音识别检查。添加 `--streaming` 可按实时节奏发送 WAV 帧并用 drain 线程验证 partial/final 流式路径；添加 `--fresh` 可强制临时重新注册。
- **Qwen IME (Free)**：无 API Key 输入框。VoxType 本地采集 WASAPI 音频并回放逆向还原的千问协议；鉴权只使用经过 SHA-256 指纹验证的兼容 `unet.dll` 原生签名器。未知 DLL 会被拒绝，不再盲目调用版本相关 RVA，也不再发送已知无效的 HMAC fallback。UTDID 从本机千问缓存或注册表取得，配置中的调试 override 使用 Windows DPAPI 加密保存。当前运行仍需要兼容的千问组件；初始化失败时走统一的备用 ASR 策略。可用性、额度和服务条款不做保证。
  - `Shell install path override` — 可选手动覆盖千问 IME 安装目录（默认从 `C:\Program Files\QianwenIME` 自动探测）。
  - UTDID override 仅保留为配置级诊断入口，不作为普通 Settings 控件展示，并在保存时使用 DPAPI 加密。
  - `Test Connection` 会检查 UTDID 获取和 ASR WebSocket 握手；启用 bundled 后处理时，还会发送一次小型 LLM 探测，并单独报告 LLM 失败。
  - `Polish (auto)` 是 bundled `VoiceInputWrite` 后处理的唯一开关。`Punctuation included` 和 `Correction included` 是只读能力提示，因为原版端点在同一个响应中完成标点和纠错，并不是三个独立 HTTP 请求。实验性的 `Rewrite selection` 代码路径仍保留用于协议研究，但当前在 Settings 中禁用，并且会在配置加载/保存时强制关闭。其请求字段仍是基于逆向证据的兼容映射，需拿到原版同场景真实请求/响应对照后才可作为正式能力启用。
  - `Debug log` 只开启本地千问协议诊断日志，不改变识别结果。
- 云端 ASR 由远端完成识别；启用 VAD 时，Qwen 和火山引擎使用本地 streaming VAD trim，批量云端后端使用 batch VAD trim 后再上传，千问 IME Free/Doubao IME 直接上传完整原始 PCM/Opus，不走本地 VAD，而是依赖服务端分段。本地标点模型在云端后端下仍不生效
- **面向全部后端的本地文本清理（默认关闭）**：`标点处理` 可选 `keep_all`（默认）、`space_replace`（标点转空格）、`remove_trailing`（每行去掉一个尾标点）；`中英/数字间加空格` 按脚本边界插空格。两者都按官方豆包输入法逆向出的规则实现：精确标点集合、尾标点保留集、纯数字旁路（`50%`、`3.14` 不被改坏）与 AutoSpace 谓词。出厂默认下最终文本**逐字节原样**通过，已由 `tests/text_post_process_test.cpp` 锁定。
- **从手动纠错中学习（默认关闭）**。开启后，在上屏 60 秒内对原输入框进行键盘编辑，VoxType 会在本地读回并提取短词对。同一纠错对在两次独立听写中被确认后进入最低权重热词。词表页可查看和删除单条，常规与输入页可清空。开启学习也允许支持热词的云端 ASR 接收已生效的正确写法。读回要求焦点已确认安全，目前覆盖支持读回的原生控件。`asr_learning_reflect_delay_ms` 表示末次编辑后的空闲等待，默认 2500 毫秒，设为 0 停止观察。
- **重试上一次录音**。符合条件的网络故障或超时后，30 秒内可从托盘重试。仅对录音焦点已确认安全的听写在内存暂存一段录音。只有确认同一个原生 Edit 或 RichEdit 控件时才自动上屏。浏览器和自绘编辑器按设置复制到剪贴板，也可从托盘「复制上次识别文本」找回。
- **麦克风与热键试录**。在「常规与输入」开启试录后，按住平时的录音快捷键说话，HUD 会反馈有没有检测到声音。试录只在本地测音量。
- **豆包会话上下文（`doubao_context_enabled`，默认关闭）**：随会话开始上传最近的对话轮次与热词，线位为官方 SDK 使用的 `extra["context"]`。服务端接受该字段，但 A/B 实测未观察到转写变化，因此保持关闭；不希望把文档文本发给服务端时请保持关闭。

**Audio & Advanced tab**（音频与高级）
- `Enable VAD` — 开启人声检测，录音前先判断是否有语音，无人声时跳过 ASR 以节省时间。5 个声学参数（`Threshold`、`Min silence`、`Min speech`、`Pad start`、`Smooth win`）一并收纳于此，识别页不再堆叠微调项。
- `VAD model` — 人声检测模型（需先开启 Enable VAD）：
  - `Silero VAD` — 轻量快速，准确率 F1 95.95
  - `FireRed VAD` — 高精度（F1 97.57，误报率 2.69%），模型仅 2.2MB；`Pad start` 与 `Smooth win` 仅对该模型生效
- `Recording diagnostics` 是 Local 与全部云端 ASR 共用的采集诊断服务，也覆盖 provider 内部 retry 和配置的 fallback：
  - `Off`（默认）不保存诊断录音。
  - `Failures only` 仅保存有分析价值的 no-speech、采集、传输、超时或阶段结果矛盾样本。
  - 如果所有采集后端都在首个 PCM 前失败，只保存含尝试后端、终止阶段/错误码及可用设备格式信息的 JSON manifest，不伪造空 WAV。
  - `All recordings` 会显式保存每次语音，并显示隐私提示。
  - `Open recordings folder` 会立即创建并打开目录；`Delete saved recordings...` 二次确认后只删除 VoxType 管理的文件组，未知文件保持不变。
  - 安装版目录为 `%LOCALAPPDATA%\VoxType\diagnostics\audio`，Portable 版为 `<portable-root>\diagnostics\audio`；文件不自动上传，最多保留 20 组、100 MiB、7 天。

**诊断音频 replay**
- `capture.wav` 与去重后的 `inputNN.wav` 均为规范 16 kHz、单声道、PCM16 文件。JSON manifest 保存设备/采集指标、哈希、VAD 元数据、stage kind、retry/fallback 原因和 provider 终态，但不保存 transcript、输入框上下文、API Key、token 或原始 provider JSON。
- 仅用 Local 离线重放，不上传音频：`.\tools\asr_audio_replay.bat --wav "<file.wav>" --backend local`
- 可重复传入 `--backend`，或使用 `--all-configured` 横向比较当前配置。显式选择云端 backend 时会上传该 WAV；streaming 默认按真实 20 ms cadence 发送，`--fast` 可关闭等待。只有传入 `--show-text` 才会把 transcript 输出到控制台，工具不会持久化它。
- BAT wrapper 会从规范运行载荷解析 DLL、bundled VAD 资源与 Portable 配置；直接运行工具时可显式传入 `--runtime-dir <path>`。带引号的 WAV/runtime 路径即使包含 `!` 也会原样传递。

</details>

<details>
<summary><strong>📦 支持的模型</strong></summary>

| 模型 | 类型 | 特点 |
|---|---|---|
| FireRedASR2 CTC int8 | ASR | 速度快，适合日常输入 |
| FireRedASR2 AED int8 | ASR | 质量更好，长句更准 |
| SenseVoiceSmall int8 | ASR | 轻量，适合低资源机器 |
| CT-Transformer 标点 int8 | 后处理 | 中英文标点自动补全 |

模型下载链接见 `download_models.ps1` 脚本，或手动从 [sherpa-onnx releases](https://github.com/k2-fsa/sherpa-onnx/releases) 获取。

</details>

<details>
<summary><strong>🤖 LLM 纠错</strong></summary>

v0.2.0 起新增可选的云端 LLM 文本纠错。默认关闭，需手动启用：

1. Settings → LLM tab → 选择供应商，填入 API Key
2. Settings → Recognition → Punctuation 设为 `Auto punctuate + LLM`

特性：
- 预设供应商使用当前文本模型标识，并自动注入各自的关闭思考参数
- Extra Params 按供应商持久化，并参与连接测试
- API Base URL 与完整 Chat Completions URL 会安全规范化
- OpenAI 兼容响应按标准路径校验，并正确解码 JSON/Unicode 转义
- API Key 使用 DPAPI 加密存储
- 仅在匹配官方端点时保守迁移已停用的预设值

</details>

<details>
<summary><strong>🏗️ 项目结构</strong></summary>

```
src/
  app/              — 程序入口、全局声明、Win32 资源
  asr/              — ASR 客户端、批量/流式 session、ASR 结果分发辅助
  audio/            — 本地 ASR 引擎、音频采集、WASAPI、FireRed VAD、流式 VAD trim
  ui/               — HUD、热键、Settings 窗口
  core/             — 共享工具、LLM 纠错、输入框上下文读取
dll/                — 运行时 DLL（sherpa-onnx、onnxruntime 等）
third_party/        — 头文件和导入库
models/             — 模型文件（不提交 git）
tools/              — 开发用协议探针与通用 ASR WAV replay
build.bat           — Visual Studio 2022 编译脚本
download_models.ps1 — 模型下载脚本
ARCHITECTURE.md     — 架构详细说明
AGENTS.md           — 开发协作者注意事项
CHANGELOG.md        — 版本变更记录
```

</details>

<details>
<summary><strong>⚠️ 已知限制</strong></summary>

- 本地、百度和 MiMo 在录音结束后输出 final；Qwen、火山引擎和 Doubao IME 可在录音期间显示 partial HUD，最终文本仍在松开后上屏
- VoxType 检测到上屏受阻或失败时，可按设置把符合条件的转写复制到当前剪贴板。关闭剪贴板历史时，可从当前剪贴板或托盘「复制上次识别文本」取回。scrcpy 读取文本只证明它收到了转写，是否上屏以手机输入框为准。
- 模型文件较大（约 3GB），首次加载需要几秒

</details>

<details>
<summary><strong>📋 更新日志</strong></summary>

详见 [CHANGELOG_zh.md](CHANGELOG_zh.md)

**最近更新：**

- **v0.13.5** — CapsLock 长按阈值改为配置项（默认 200ms），并修复松键抢先于判定定时器时已达阈值的按键被误判为短按

- **v0.13.3** — 支持 scrcpy 剪贴板保护粘贴，恢复 Codex 桌面端输入框取字，新增短时录音重试、本地试录和键盘编辑后读回
- **v0.13.1** — 新增注入前目标就绪校验与停录窗口锚点防误投（`copy_to_clipboard_on_failure`、`clipboard_fallback_on_window_switch`），在焦点丢失、切换窗口或目标不可编辑/提权拦截时自动将非敏感文本保留到剪贴板并提示，新增托盘菜单「复制上次识别文本」，并修复 LLM HUD 提示被 200ms 定时器覆盖的问题
- **v0.11.9** — 不再向浏览器索取无障碍能力（此前会让浏览器一直变慢，只有重启浏览器才恢复），改用可选的 Chrome/Edge 配套扩展经 Native Messaging 读取浏览器内焦点输入框；浏览器路径现在 fail-closed，绝不回退到 UI Automation
- **v0.11.8** — 新增可选的语音文本清理（标点模式与中英/数字间空格，默认关闭）、从用户自身修改中本地学习、可选的豆包会话上下文上传（默认关闭）；加固共用文本/词表/提示词路径，保证其余后端在默认配置下逐字节不变
- **v0.11.7** — 修复热键看门狗反复停录/启动，加固锁屏取消与剪贴板回滚，加入 FIR/Sinc 重采样及静音、录音边界处理，扩充离线回归检查
- **v0.9.27** — 新增 Microsoft MAI Transcribe 2 batch ASR，支持 OpenRouter/Azure 双通道、独立 DPAPI 凭据、final-only Settings 提示、retry/fallback/诊断/replay 共用链路及离线协议回归测试
- **v0.9.25** — 为全部 ASR stage 增加共用失败录音诊断、有界本地 WAV/JSON 留存、Settings 打开/删除入口、通用跨后端 WAV replay 和回归测试；同时更新并加固 LLM 供应商/请求链路
- **v0.9.9** — 恢复 Local 及其他 batch ASR 后端的共用录音中 HUD 音量动画；音量条重新亮起并跳动，同时保持 v0.9.3 的云端“先启动采集”顺序不变
- **v0.9.8** — 统一 CMake/Ninja 发布链路，提供已验证的 Portable 与 MSI 包、MSI 升级/目录选择、便携版数据隔离和开机自启动设置
- **v0.9.7** — 新增隐私安全、有界轮转的 ASR 诊断日志和结构化 primary/fallback 生命周期事件；流式 primary 在松手前回报失败时会延后到完整 PCM 保存后再决定 fallback，不再绕过已配置的备用后端
- **v0.9.6** — Doubao IME 现在可作为 fallback ASR 目标，通过 recorded-PCM helper 重放同一段录音，支持凭据刷新/写回、云端耗时统计、Settings 选择，并保持 raw PCM 上传不走本地 VAD trim
- **v0.9.5** — Recognition tab 新增 fallback ASR 后端，batch/streaming 失败串行 fallback，fallback 启用时缩短 streaming final 等待，ASR/LLM result metadata 支持 debug，Local 作为 fallback 时预加载模型
- **v0.9.4** — 豆包输入法实验 `doubao_ime` 流式云端 ASR 后端、静态 Opus 1.6.1、凭据 bootstrap/reset UI、protocol/WAV/streaming 诊断 probe、长录音聚合修复，以及 Qwen/火山/Doubao IME 共用的清屏 streaming partial HUD
- **v0.9.3** — 火山引擎快速连续录音头部音频丢失修复、streaming VAD 双处理修复、连接复用/超时调优、active request 快速取消、Qwen/火山启动和停止流程清理
- **v0.9.2** — HUD DPI 适配渲染、火山引擎/Qwen WebSocket 双关和数据竞争修复、Qwen activeClient UAF 修复、重试路径 abort 检查
- **v0.9.1** — 云端 ASR 架构稳定版、小米 MiMo ASR（`mimo-v2.5-asr`）后端、Qwen/火山引擎 streaming session、共享 streaming/batch VAD trim core、百度同 PCM 重试和 token refresh retry、源码目录分类
- **v0.9.0** — Qwen ASR（`qwen3-asr-flash-realtime`）后端、边录边发和 partial HUD、默认 Manual turn detection、Qwen watchdog/replay 重试、统一 ASR session/dispatcher/result 架构
- **v0.8.7** — 火山引擎重试识别：断连音频缓冲 + 全量 PCM 重试、自适应 finalize 超时、统一 ASR 错误分类、无文本 close 处理
- **v0.8.6** — 火山引擎连接复用优化（连续快速录音延迟从 ~1.8s 降到 ~0.4s）、3s 过期检测 + hSession 连接池清理、内部重试时间判断、外部递增重试策略
- **v0.8.5** — 输入框上下文（UIA/MSAA/WM_GETTEXT 读取输入框文本作为 ASR 上下文）、上下文逻辑重构（输入框优先、历史兜底、去掉窗口标题）、移除加速首字参数、设置界面重组
- **v0.8.4** — 修复火山引擎 no-speech drainThread.join() 阻塞 17+ 秒（先关 WebSocket 再 join）、watchdog 线程句柄泄漏崩溃、SendMessage(WM_PASTE) 阻塞 UI 线程
- **v0.8.2** — 修复火山引擎 nostream/async 结果丢失、长录音截断、WinHttpCloseHandle 死锁、逻辑死锁、短音频误报超时、HUD 定时器竞态
- **v0.8.0.1** — 修复火山引擎 nostream 无语音时卡死（WinHttpWebSocketReceive 1ms 超时不生效）
- **v0.8.0** — 流式 VAD（录音期间实时语音检测，跳过静音）、火山引擎 nostream/async 长录音卡死修复、HUD 音量条语音检测变色、watchdog 录音期间续期、代码质量修复
- **v0.7.5** — 火山引擎 WebSocket 挂死修复（forceAbort）、连接预热、连接过期重建、WinHTTP 代理修复、超时调优、日志精简
- **v0.7.4** — 微信中文输入法粘贴修复（WM_CHAR 绕过 IME）、IMM32 输入法状态切换、Unicode SendInput fallback、Force Unicode Input 菜单
- **v0.7.3** — WASAPI Shared Mode 录音（48kHz→16kHz 重采样 + waveIn 降级）、Debug Mode 控制台每阶段计时、百度 ASR 响应解析修复

- **v0.7.2** — 线程安全修复（火山引擎线程 join、百度 Token mutex、VolcDebugLog mutex）、SSL 证书验证恢复、`g_volcAudioCs` 泄漏修复、工具函数去重到 `utils.h`、模型下载器异步化、`AsrEngine::lock` 封装
- **v0.7.1** — `bigmodel_nostream` 加速（跳过中间接收）、WinHTTP 连接复用、`ExtractJsonStr` 转义修复、线程安全修复
- **v0.7.0** — 火山引擎 ASR 全参数支持、热词/替换词表、对话上下文、`corpus` 合并修复、`context` 格式修复
- **v0.6.2** — Settings UI 样式统一化：`UiStyle` 命名空间、所有 tab 行间距一致
- **v0.6.1** — ASR 模型启动预加载、onnxruntime/sherpa-onnx DLL 延迟加载、火山引擎 LLM 纠错修复
- **v0.6.0** — 源码从单文件重构为多模块架构
- **v0.5.0** — Cloud ASR UI 重构、async 模式修复、Shortcut 合并到 Recognition
- **v0.4.0** — 火山引擎（豆包）流式 ASR 接入（WebSocket）
- **v0.3.0** — 百度智能云 ASR 接入
- **v0.2.1** — 多供应商预设系统、LLM Prompt 独立 Tab、Extra Params
- **v0.2.0** — FireRedVAD 接入、云端 LLM 纠错模块
- **v0.1.4** — C++ 直接调用 sherpa-onnx，移除 Python 依赖

</details>

---

## Acknowledgments

- [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) — ASR / VAD / 标点推理引擎
- [FireRedASR](https://github.com/FireRedTeam/FireRedASR) — 高精度中文 ASR 模型
- [FireRed VAD](https://github.com/FireRedTeam/FireRedAudio) — 高精度 VAD 模型
- [Silero VAD](https://github.com/snakers4/silero-vad) — 轻量 VAD 模型
- [onnxruntime](https://github.com/microsoft/onnxruntime) — ONNX 推理引擎
- [百度智能云](https://ai.baidu.com/tech/speech/asr) — 百度云端 ASR API
- [火山引擎语音技术](https://www.volcengine.com/docs/6561/1354869) — 火山引擎（豆包）流式 ASR API
- [阿里云百炼 Qwen ASR](https://help.aliyun.com/zh/model-studio/qwen-asr-realtime-interaction-process) — Qwen ASR Realtime API
- [小米 MiMo](https://platform.xiaomimimo.com/docs/zh-CN/usage-guide/Speech-Recognition) — MiMo ASR API
