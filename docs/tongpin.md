# 万人同频 · 3～5 台联调指南

手机 App 分发，各台吧唧独立接收。单机 Web 和 BLE 入口保留。群发没有 Web 入口，接收不依赖蓝牙绑定，首次配网可沿用设备菜单或已有 App。

## 取代码

新目录可以直接克隆，避免覆盖旧的本地签名配置。

```sh
git clone --branch feature/wannian-tongpin https://github.com/gaff6669/wofi.git wofi-cast
cd wofi-cast
```

已有该分支的工作副本可执行 `git pull --ff-only`。如果本机有未提交的改动，先保存，尤其是个人的签名设置。不要上传私钥、证书密码或本地配置。

## 生成鸿蒙调试包

1. 用 DevEco Studio 打开仓库内的 **HarmonyBadge** 文件夹，等待工程同步。该目录包含 hvigorfile.ts 和 build-profile.json5。模块为 entry，产品为 default，包名为 com.pengtou.badgelite。
2. 在 SDK Manager 中检查工程要求的 SDK。仓库的 compileSdkVersion 和 targetSdkVersion 写的是 26.0.1，兼容版本为 HarmonyOS 6.0.0（API 20）。如同事已有可编译环境，优先沿用。TCP 服务停止接口需要 API 20。
3. 在鸿蒙手机中打开开发者模式与 USB 调试，连接电脑、解锁并信任调试。选择 **File → Project Structure → Signing Configs**。工程没有附带签名。已有手机安装旧版时优先沿用原签名，新测试机可登录华为开发者账号，勾选 Automatically generate signature 后完成配置。
4. 选中 entry、debug 和实际手机，点 **Run** 即可编译、安装并启动。如果有签名冲突，不要卸载保存着本地作品的旧应用。先找回同一签名或换一台测试手机。
5. 需要单独交付 HAP 时，在 Build 菜单选择 **Build Hap(s)/APP(s) → Build Hap(s)**，不同版本菜单文字略有区别。签名成功后检查 `HarmonyBadge/entry/build/outputs/default/entry-default-signed.hap`。只有 unsigned 文件时回到签名配置检查。调试包只能发给签名描述文件已包含的测试设备。

参考 [华为调试签名](https://developer.huawei.com/consumer/cn/doc/harmonyOS-guides/ide-hmos-signing/) 和 [HAP 构建说明](https://developer.huawei.com/consumer/cn/doc/games-guides/games-2dx-generate-project-0000002296123910/)。

## 编译吧唧

在仓库根目录激活 ESP-IDF 6.1，按 [固件说明](../BadgeFirmware/源码包说明.txt) 准备原工程的签名密钥和本地参数。沿用原来的 ESP32-S3-Touch-AMOLED-1.75C 烧录流程。macOS 上执行以下命令只编译，不烧录。

```sh
cd BadgeFirmware
bash build-mac.sh
```

- 确认生成的 build-mac/sdkconfig 中有 CONFIG_WOFI_WEB_CONSOLE=y 和 CONFIG_MUSE_PIXEL_AVATAR=y。两端改动都要更新。
- 检查签名应用未超过 4 MiB OTA 分区，脚本输出在 BadgeFirmware/out/muse-gadget-v04-mac.bin。这个文件是应用镜像，不能当作从地址 0 开始的完整 Flash 镜像。
- 测试旧设备时保持原签名信任链和分区。不要为本次联调擦除 NVS 或整片 Flash。

## 真机测试顺序

仅在可信测试网使用公开测试图。会话号、六位核对码和 CRC32 均不提供加密认证。能监听通知的同网设备可能下载图片或伪造回执。不要用来发送隐私图片或在公共网络演示。

1. 先让手机和一台设备连到同一路由器，设备使用 2.4 GHz。关闭测试网络的客户端隔离。若已开单机 Web，先进入 Web 点 Stop。随后再单独验证手机本身提供热点的场景。
2. 吧唧圆屏顶部下拉，点 **Cast**。Waiting 表示监听，等待窗口 60 秒。Offline 表示尚无有效地址，Busy 表示存在其他传输、资源不足或端口占用。
3. 手机进入 **图库 → 主题图或我的作品详情 → 万人同频 → 开始同频**。保持页面在前台，30 秒内核对吧唧和 App 的六位数字，相同才在每台设备点 OK。陌生请求请返回。
4. 默认模式确认后直接下载展示。开启 **统一揭晓** 后先等待各台显示 Ready，手机显示的就绪数量达到预期后，在倒计时结束前点 **统一揭晓**。尚未就绪的设备不参与，取消和超时均不揭晓。
5. 检查手机去重送达数。设备轻触图片恢复本地显示，或按原有电源键返回。下一次接收重新打开 Cast。默认不写 Flash，长按当前同频图片可收藏到图库，轮播在临时页面期间暂停。已展示的图片会保留到本机退出或被其他操作打断。
6. 增加到 3～5 台，分别测试重复发送、停止、返回、切换页签、退后台、断网、BLE 上传和 Web 回归。用高速视频量首尾屏切换差，日志中的 ms 包含人工等待揭晓时间，不等于纯传输耗时。

没有收到数字时，先确认同一 IPv4 子网、设备开启 Cast、手机允许局域网访问、UDP 45821 广播可达。已出现核对码却下载失败时，再检查设备能否回连手机 TCP 45822。部分手机的共享网络会阻断上述流量，换用测试路由器可帮助定位。发送端没有用默认网络类型强制拦截手机共享场景。

## 长按收藏

1. 同频图片出现后，轻触退出。未收藏的图片在退出或重启后消失。
2. 长按画面直到出现 Saving...，松手后继续展示。Saved #N 表示已保存到本机图库第 N 个位置，Already saved #N 表示相同 JPEG 已在图库。连续收图时，保存的是长按触发那一刻的底图，动效不写入图片。
3. 退出 Cast，通过 Web 刷新图库或在设备上切图查看。验证重启后图片仍在，原先的手动选图没有被改写。手机的同频送达计数只代表展示回执。
4. Gallery full 表示没有可用空位，请手动清理图库。Busy - retry、Low memory 或 Save failed 表示未确认保存成功，请检查图库再试。不会自动覆盖或删除图片。

新版鸿蒙发送端优先按图库单张 65,516 字节的上限编码。压缩后仍超限时保留最大 256 KiB 的临时展示能力，并在手机上提示。旧版发送端也可使用，超过图库上限时设备只做临时展示，长按提示 Image too large。无需修改协议、分区或清空原图库。

## 动效与回执验证

- 完整验证请同时更新固件和鸿蒙 App。只更新固件时，旧 App 仍按旧期限等待回执。协议字段不变。
- 默认逐次确认。只有可信测试网的开发构建才适合按 [README](../README.md) 开启免确认连续接收。连续模式在首页和 Cast 页等待有效的新会话，重复通告不会重复切图。请测试上一张图仍在显示时发下一张，再测试退出、断网和重新入网。
- 在 Web 控制台分别开关星光、飘雪、爱心和流光，检查切图、暂停和全关后有无残影。流光沿用 80 ms 的目标刷新间隔，其余动效按 40 ms 调度。缩放实际变化时由 LVGL 更新整图。图库与 Cast 共用精灵缓存，最后一个使用者关闭或退出后释放。
- 统一揭晓共用 SHOW 信号，各机使用自己保存的动效设置和本地动画时钟。没有同步相位或修改其他设备的动效配置。
- 固件提交帧后最多等 3.5 秒确认绘制。手机发完图片后，预载模式最多等 12 秒就绪，发送 SHOW 后最多等 5 秒确认。即时模式给传输、解码和绘制合计留出 17 秒回执窗口。上述时间均为上限。
- 仓库根目录运行 `python3 tests/test_tongpin_loopback.py` 可在 Linux 回环网络验证五端接收、延迟、超时、取消、重试和连续会话。测试替换了硬件和 NetworkKit 接口，不能据此推断真机帧率。

## 协议与实现范围

- 鸿蒙端代码在 entry/src/main/ets/pages 下的 WifiCast.ets、TongpinWire.ets、Index.ets。发送端复用已有 JPEG 压缩和 CRC32，最多 16 个活跃下载。前台每 500 ms 通告一次，能取得 IPv4 前缀时交替用子网广播和有限广播。先 listen 再订阅 TCP 连接事件，UDP 先 bind 再设置广播。停止即停止通告，即时模式允许正在传输的连接最多 17.5 秒收尾，揭晓后最多 5.5 秒。收齐回执就立即结束，离开页面会直接清理。
- 固件 main/tongpin.c 使用独立任务，默认只有用户打开 Cast 才监听。只接受同一子网和固定端口，人工确认后才连接。每次打开处理一个会话。仅凭同一来源和同一会话的新通知才会重试，最多三次重试。失败时返回本地页面可继续使用原图。
- JPEG 为 466×466 三分量基线，最大 262144 字节。先核验长度、CRC 和解码结果，再把 PSRAM 临时帧交给 LVGL。已有图库和名称、槽位不变。成功回执指 LVGL 已触发图片绘制完成事件，不等于光学仪器量到的亮屏时间。

| 方向 | 长度 | 字段顺序（数字小端） |
|---|---:|---|
| UDP 通知 | 22 B | BCC1，版本/类型/格式/flags 各 u8 为 1/1/1/0 或 1/1/1/2，会话 u32，端口 u16，长度和 CRC32 各 u32 |
| TCP 请求 | 12 B | BCQ1，会话和设备 ID 各 u32 |
| TCP 响应 | 18 B | BCR1，状态和格式各 u8，宽和高各 u16，长度和 CRC32 各 u32 |
| 设备回执 | 1 B | 0 已绘制，1 数据错误，2 解码或展示失败，3 本机忙 |

响应状态 0 后接正文，1 会话结束，2 发送方忙，3 不支持，4 内部错误。默认 flags=0 沿用 v1。可选扩展 flags=2 表示解码后先在原 TCP 连接写 0x10 READY，等待手机在该连接发 0x11 SHOW，再展示并返回最终回执。两端都需支持扩展。这是共同触发，未做时钟校准，不保证帧级同步。旧实现若忽略 flags 可能提前展示。

## 主机测试

Linux 环境需要 Python 3、Pillow、Node 24、C 编译器和 pthread。在仓库根目录运行。

```sh
python3 tests/test_tongpin_wire.py
python3 tests/test_tongpin_loopback.py
python3 tests/test_batch.py
python3 tests/test_firmware.py
```

回环用例以 Node 适配 NetworkKit，复制 UDP 通知到各回环地址，通过真实 TCP 连接驱动 C 接收进程。测试校验码、分段、五端展示、统一揭晓、取消、解码失败和坏包重试。芯片解码、LVGL、手机网络策略、实际无线广播和签名构建仍需真机验证。
