# 碰个头 · Swap 双机联调

两台 Waveshare ESP32-S3 1.75C 使用同一份固件。功能随工程默认的 CONFIG_WOFI_WEB_CONSOLE=y 构建。无需更新鸿蒙 App，交换时无需手机和路由器。

## 编译

在已配置 ESP-IDF 6.1 和本地签名的仓库根目录执行。先保留自己的未提交改动、签名和本地配置。

```sh
git fetch origin
git switch feature/badge-exchange
git pull --ff-only
bash BadgeFirmware/build-mac.sh
```

按原流程分别烧录。确认编译日志有 badge_exchange.c，检查 app 分区余量。此版本未改分区或图库结构，无需擦除图库。若本地已有旧 build-mac/sdkconfig，检查 CONFIG_WOFI_WEB_CONSOLE=y 和 CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y。

## 两台设备走一遍

1. A、B 各在本地图库选一张不同 JPEG。可先用 Web 发送并选中，然后在 Web 页面点 Stop 关闭热点。退出手机 Cast 临时展示。建议首次测试暂停轮播。
2. A 顶部下拉点 Swap。B 在亮屏的本地图片上快速双击同一位置，两次松手间隔不超过 320 毫秒。原单击开关轮播会稍有延迟。扫描会暂时中断原 Wi-Fi，不能同时开 Web、配网或传图。
3. 双方在 15 秒内进入搜索。只有一个候选持续约 1.2 秒会进入核对页。多台时用 Next 轮选，再点 Select。Me 是本次随机标识，Peer 应对应对方的 Me。列表最多 8 台，按接收信号排序，信号强弱不保证物理距离。
4. 两台的 Match 六位数字必须完全相同，确认对方身份后双方各点一次 Swap。核对阶段约 30 秒。选错、数字不同或不认识对方就点 Back，重新进入。单方确认不会发图。
5. 等待 Connecting、Exchanging。成功显示 Swapped! 和对方图片。长按收藏，轻触退出。收藏成功后从本地图库切换查看，重启检查原图和收藏图都在。未收藏的临时图退出后消失。
6. 再试一次互换，接着验证 Web、手机 Cast、左右切图和单击轮播。若一方取消，对方可能要等到超时或手动返回。传输已开始时退出无法撤回已经发出的数据。

## 排查

| 提示 | 检查 |
|---|---|
| Select a local JPEG | 先选本地 JPEG。旧 RGB565、空图库及未收藏的临时图不能直接交换 |
| Busy - retry | 等待热点、扫描、配网、上传或上次交换清理结束，再试。检查内存 |
| Timed out | 确认双方同时进入、选中了彼此并都点了 Swap |
| Key setup failed | 检查 PSA P-256 ECDH 和 SHA-256 支持，或重新发起以排除异常广播 |
| Swap failed | 检查串口 badge_swap、Wi-Fi、DHCP 和 JPEG 日志。phase 4 为建链，5 为传输。断线后先返回重试 |

## 实现与验证范围

发现使用 STA 信道 1，ESP-NOW 约每 300 毫秒通告一次。P-256 临时公钥决定临时热点角色，双方按各自屏幕核对匹配码。会话派生独立的 WPA2 密码、确认凭据和 TCP 角色凭据。临时热点限制一个客户端，TCP 45824。交换双方的原始图库 JPEG，单张最多 65,516 字节，校验长度、CRC32 和解码结果后显示。各自应用本地特效。任务清理后尝试恢复之前的 STA 配置、信道、省电设置及连接，重连耗时与环境有关。

在主机运行 python3 tests/test_exchange.py（需要 C 编译器和 zlib 开发文件）以及 python3 tests/test_firmware.py。前者使用模拟的 ESP-NOW、时钟、按键和密钥结果，使用真实进程间流式套接字验证两个方向、角色校验和坏帧处理。主机测试不覆盖实际无线链路、PSA 后端、硬件解码、内存峰值、触屏及 Wi-Fi 恢复。请用两台实机验证，并用第三台测试选人和拒绝。首版仅用于联调。
