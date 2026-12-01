# 开发与构建

当前构建脚本面向 macOS ARM64，设备目标为 `arm-linux-musleabi`／Cortex-A9，静态链接。需要 Python 3、make、tar、macOS C 编译工具链；界面测试需要 Node.js 18 或更新版本。无需 Xcode 工程。

## 准备依赖

```sh
python3 tools/fetch-deps.py
```

脚本从依赖记录中的官方地址下载 Zig 0.15.2、Mbed TLS 3.6.8 和 curl 8.23.0，检查已固定的 SHA-256 后解压。下载文件与解压目录均不提交 Git。cJSON 源码和 CA 证书集已包含在仓库中。

## 构建

```sh
python3 tools/build-deps.py arm native
python3 tools/build-app.py arm native
```

ARM 程序位于 `build/arm/market-agent`，macOS 验证程序位于 `build/native/market-agent`。设备运行程序的 SHA-256 见安装包清单。依赖或编译器变化可能影响最终文件校验值。

## 本地预览

```sh
build/native/market-agent --root . --demo --stay --port 8641
```

浏览器打开 `http://127.0.0.1:8641/`。演示模式不访问 Finnhub，只有内置示例的部分标的有模拟报价。演示报价不代表实时行情。

需要真实数据但不启用自动取数／WebSocket 时，可使用 `--manual-only` 替代 `--demo`。该模式只在点击“刷新”后请求报价，适合与 Kindle 共用 Key 的电脑预览。

真实运行前，将 `secrets.example.json` 复制为 `secrets.json` 并填入自己的 Key。使用真实 Key 时，程序仍按交易时段限制取数。

## 验证

```sh
python3 tools/test-data.py
python3 test/http_test.py
npm ci --prefix tools/dom-tests
node test/ui_test.cjs
node test/countdown_test.cjs
python3 test/install_test.py
python3 test/lifecycle_test.py
```

安装测试需要先生成下述设备安装目录。测试中的行情响应使用本地模拟数据；不要用运行真实行情的方式代替交易日历与门控测试。

## 打包

```sh
python3 tools/package.py
```

生成 `release/kindle-market-device.zip` 和 `release/checksums.json`。设备包包含已构建的 ARM 程序、界面、通用示例自选、CA 证书、交易日历、安装工具及许可证，不包含真实 Key。本机存在 `secrets.json` 时，打包工具还会检查该 Key 是否误入文件。

公开仓库随附的二进制沿用设备已回读核对的构建；发布前应同步更新 WAF 版本号、打包版本与验收记录。
