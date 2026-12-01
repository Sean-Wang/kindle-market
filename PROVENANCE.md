# 依赖与实现记录

- 编译器：Zig 0.15.2，官方 macOS ARM64 工具，下载包校验通过。
- 设备目标：arm-linux-musleabi，Cortex-A9，静态链接。选择此方式以减少对旧 Kindle 用户空间运行库的依赖。
- 安全连接：Mbed TLS 3.6.8，LTS 分支。启用证书与主机名校验，不提供跳过校验或明文回退。
- HTTP 与 WebSocket：curl 8.23.0，启用 HTTPS 与 WSS，其他大部分协议关闭。
- JSON：cJSON 1.7.19，解析嵌套限制为六十四层。
- CA：curl.se 提供的 Mozilla 证书集；保留原文件，下载 SHA-256 见 dependency-receipt.json。
- 随机源：设备 /dev/urandom，明确实现 Mbed TLS 硬件熵回调，避免把新内核随机系统调用作为必要条件。
- WAF、应用注册与 LIPC 属性参考 Kindle Modding 文档和 ngxson/hobby-kindle-waf。应用代码独立实现，不使用上游 Key。
- 仿真工具与 Debian 镜像仅用于本机验证，不进入设备安装包。

来源：

https://ziglang.org/download/
https://github.com/Mbed-TLS/mbedtls
https://github.com/curl/curl
https://github.com/DaveGamble/cJSON
https://curl.se/ca/cacert.pem
https://kindlemodding.org/wafs-and-mesquite/index.html
https://kindlemodding.org/kindle-apps-and-services/com.lab126.appmgrd.html
https://kindlemodding.org/kindle-apps-and-services/com.lab126.powerd.html
https://github.com/ngxson/hobby-kindle-waf

## 交易时段与数据来源

- 行情提供方为 Finnhub；需要自行申请 API Key。Quote 字段 c 为当前价，pc 为前收盘价。
- 日历使用 Finnhub market-holiday 接口；项目附带 2023–2027 年美股交易日历，程序在交易日开盘后更新，过期时停止取数。
- 美东时区规则为 EST5EDT,M3.2.0/2,M11.1.0/2。
- 原创应用代码使用 MIT 许可证；cJSON、curl 与 Mbed TLS 的许可证保留在 vendor/ 与 licenses/。CA 证书集保留原始许可说明。

参考文档：

- https://finnhub.io/docs/api/quote
- https://finnhub.io/docs/api/market-holiday
