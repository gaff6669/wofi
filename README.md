# WoFi · 电子吧唧

这个分支在 Waveshare ESP32-S3-Touch-AMOLED-1.75C（466 × 466）上增加了本地 Web 控制台。网页随固件一起构建，无需手机 App、外网或额外的 Web 服务器。原始源码保存在 [original-20261217](https://github.com/gaff6669/wofi/tree/original-20261217)。

**验证阶段**　已有主机端回归测试。尚未完成 ESP-IDF 目标编译、DevEco Studio 构建和实体设备联调。这个分支没有可直接刷入的固件。

## 使用设备

1. 在带有本分支固件的吧唧上，从圆屏顶部下拉，点左下方的 **Web**。这里之前是尚未接入的碰一碰入口。原有 Wi-Fi 设置和蓝牙传图入口保留。
2. 用手机或电脑连接屏幕上的 **WOFI-XXXX** 热点，输入当次显示的 12 位密码。系统提示无互联网时保持连接。
3. 在浏览器地址栏输入 **http://192.168.4.1/**，使用 HTTP。页面没有外部字体、脚本或跟踪服务。
4. 选择本地图片，拖动并缩放构图，选择空位，点「发送并选中」。设备先保存再切换，切图成功会退出热点说明页。网络异常时先刷新图库检查写入结果。
5. 可从图库选图，设置亮度、静音、轮播，删除未选中的图片。Web 端不覆盖已有图片，满库须先腾出空位。旧 RGB565 可以选中，暂不提供网页缩略图。
6. 下拉并再次进入 **Web** 可查看剩余时间或点 **Stop**。热点仅允许一台终端连接，从开启起 10 分钟自动关闭。若手机保留了上一次热点，请以设备当前的名称和密码为准。

## 无硬件体验

使用 Python 3 在仓库根目录执行以下命令后，用浏览器打开生成的 WoFi-Demo.html。无需运行常驻服务。这份文件使用原包的四张测试图，模拟接口保留在页面内存中。刷新会重置所有操作。

```sh
python3 tests/make_demo.py
```

## 目录与构建

| 路径 | 用途 |
|---|---|
| [clients/web/console.html](clients/web/console.html) | 设备直接提供的响应式页面，包含本地裁剪、编码和 CRC32 |
| [BadgeFirmware](BadgeFirmware) | 保留原有 SDK 目录和构建脚本 |
| [HarmonyBadge](HarmonyBadge) | 兼容原有蓝牙协议的鸿蒙 App |
| [docs/web-api.md](docs/web-api.md) | 热点生命周期、HTTP 协议和验收清单 |
| [tests](tests) | 主机端、客户端和浏览器回归用例 |

按 [固件说明](BadgeFirmware/源码包说明.txt) 准备 ESP-IDF 6.1、依赖和个人开发签名，遵守原机 OTA 信任链。保留完整仓库结构，构建时会从固件目录引用根目录下的 clients/web/console.html。不要提交个人令牌、Wi-Fi 密码、签名私钥或本地配置。

```sh
cd BadgeFirmware
bash build-mac.sh
```

工程配置启用 CONFIG_MUSE_PIXEL_AVATAR、CONFIG_ESP_WIFI_SOFTAP_SUPPORT 和 CONFIG_WOFI_WEB_CONSOLE。使用过旧构建目录时，先备份自定义配置，使用全新构建目录核对生成的 sdkconfig。确认镜像小于当前 4 MiB OTA 分区。构建命令不烧录，不调整分区。鸿蒙构建沿用 [原说明](HarmonyBadge/源码包说明.txt)。

## 回归测试

从根目录运行。主机测试需要 Python 3、C 编译器和 Node.js 24。页面脚本测试需要 @napi-rs/canvas。真实浏览器测试另需 Python Playwright、Pillow 及 Chromium，可用 CHROMIUM_PATH 指定可执行文件。

```sh
python3 tests/test_firmware.py
python3 tests/test_batch.py
python3 tests/make_demo.py
node tests/test_console.cjs WoFi-Demo.html
python3 tests/test_web.py
cd BadgeFirmware/muse-esp32s3-ml307c-engineering-20261208-r3/esp32
python3 -m unittest discover -s tests -p test_muse_wifi_keeper.py
python3 -m unittest discover -s tests -p 'test_wifi*.py'
```

- 固件测试编译真实图库、命令处理、HTTP 业务函数和 JPEG 头解析，使用内存分区模拟 Flash，替代 NVS、无线电和 ROM 解码。无法覆盖射频、真实重启或供电行为。
- 鸿蒙用例从源码提取传输函数模拟三个连续上传及选图回执异常。Web 脚本用例用简化 DOM 和实际画布编码模拟上传回执丢失、切图失败、设置和删除。
- 浏览器用例将设备 HTML 连接到模拟 HTTP 接口，检查 390 和 1280 像素宽度及图片尺寸。设置 SCREENSHOTS 为已存在的目录可保存截图。
