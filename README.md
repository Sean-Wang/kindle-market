# Kindle Market · 自选行情

在 Kindle 墨水屏上显示美股价格和涨跌幅。Kindle 直接连接 Finnhub，日常使用只需要 Wi-Fi，无需电脑、树莓派或云服务器常开。

当前版本：**1.0.5**。目标设备：**Kindle Paperwhite 3／第七代，固件 5.16.2.1.1，已越狱**。其他设备与固件尚未验证。

## 显示与操作

- 黑白双列卡片，每行两只、每页六只，最多三十只、五页；也可切换单列。
- 大号股票代码、价格和整宽涨跌幅色块；底部统一显示行情时间。
- 设置中编辑“代码 名称”，中文名称可自定义；支持手动翻页及 Kindle 手势接口。
- 屏幕刷新间隔可选 15／30／60／300 秒，底部显示倒计时。
- 从书库打开，提供退出、设备自检和恢复休眠入口。
- 应用前台运行期间阻止自动休眠，退出后恢复原设置；不强制设置前光亮度。

## 行情规则

只显示**美股常规交易价格及相对前收盘价的涨跌幅**。不显示盘前盘后行情，暂不支持港股和其他交易时区。

交易时段按美东时间、夏冬令时、节假日及提前收盘日判断。休市断开实时订阅并停止 Finnhub 请求；收盘约三十秒后，允许每只股票补抓一次并保存收盘快照，随后停止取数。错过收盘补抓窗口时，保留缓存直至下次开盘。

后台 WebSocket 接收频率与屏幕刷新间隔分别控制。屏幕每三十秒刷新不代表每三十秒额外请求一次 Finnhub。数据是否实时、标的覆盖和 API 配额取决于自己的 Finnhub 账户权限；本仓库不提供行情数据授权。

内置交易日历覆盖 2023–2027 年，程序在交易日开盘后更新；日历失效时停止取数并提示更新。断网保留实际报价和时间，不将失败显示为零价格。

## 安装

1. 确认设备已按 [Kindle Modding 官方指引](https://kindlemodding.org/) 完成适用的越狱。安装包不包含越狱程序。
2. 下载 [设备安装包](release/kindle-market-device.zip)，解压后进入 `kindle-market-device` 文件夹。
3. 申请自己的 [Finnhub API Key](https://finnhub.io/)，在电脑创建 `.env` 文件，只写一行：

   ```dotenv
   FINNHUB_API_KEY=你的密钥
   ```

4. 用可传数据的 Micro-USB 数据线连接 Kindle，屏幕应显示“USB 驱动器模式”。macOS 上运行：

   ```sh
   python3 install-macos.py --install --key-file /你的配置文件所在目录/.env
   ```

5. 安全推出 Kindle，先打开书库中的“行情自检”，再打开“自选行情”。

首次安装工具会检查文件完整性并拒绝覆盖现有应用或书籍。已有安装升级前，应备份设备的应用配置，保留 `secrets.json`、`settings.json` 和 `runtime/`。完整说明见 [设备使用说明](README-device.md)。

## 开发

原生服务使用 C11、curl、Mbed TLS 与 cJSON；界面使用 ES5 和适合旧 WebKit 的 CSS。服务只监听设备的 `127.0.0.1:8641`，本地写操作使用会话令牌。

源码结构、macOS ARM64 构建步骤和验证命令见 [开发说明](BUILDING.md)。仓库只包含密钥格式示例；不要提交自己的 `.env`、`secrets.json` 或设备运行目录。

1.0.5 已写入目标设备并完成文件回读校验；最新 UI 的照片验收及真实开盘／收盘周期仍需继续验证。验证范围见 [验收记录](VALIDATION.md)。

## 许可证与来源

原创代码使用 [MIT License](LICENSE)。第三方依赖保持其原许可证，见 [licenses](licenses)、[cJSON 许可证](vendor/cJSON-LICENSE) 与 [依赖来源](PROVENANCE.md)。

本项目为独立实现，灵感来自 Kindle 行情屏及股票桌面组件；不包含 KindleStockTickerDisplay 的源码，与 Amazon、Finnhub、富途没有隶属关系。
