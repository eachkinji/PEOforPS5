# 从源码构建 PEOforPS5

只想在 PS5 上使用模组，请看[下载、安装与启动](../README.md#开始使用)。以下步骤适用于 Linux 和 WSL。

## 准备环境

- 安装 Make、Clang 18、LLD 18、LLVM 18、Python 3、NumPy 和 Pillow。
- 安装 [ps5-payload-sdk v0.50](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.50)，下文以 `/opt/ps5-payload-sdk` 为例。
- 将 [FruitBasket v0.3.7 源码](https://github.com/hadobedo/FruitBasket/tree/460c8191f0eec90470b9a1b6a05c26ee4dd3b672) 放到 `../FruitBasket`，或按实际位置修改下方变量。构建四款内置应用需要其中的 SDK。

## 编译

在仓库根目录执行以下命令。

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
export FRUITBASKET_DIR="$PWD/../FruitBasket"
export LLVM_CONFIG=/usr/bin/llvm-config-18
export PATH="/usr/lib/llvm-18/bin:$PS5_PAYLOAD_SDK/bin:$PATH"
export HOST_CC=clang-18

make RES_CC=clang-18 RES_LD=ld.lld-18 syntax-check loader-check all test phone-check
python3 tools/package_phone.py
```

发布文件为 **`build/PEOforPS5_v1.37.0.elf`**，已内置驻留模块和四款手机应用。运行时需要的手机框架由 [FruitBasket 作者单独发布](https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.7)。

Windows 用户也可以先在 WSL 中准备上述依赖，然后在 PowerShell 运行 `.\build_wsl.ps1`。可使用 `-SdkPath` 和 `-FruitBasketPath` 指定 WSL 中的路径。

## 常用命令

| 命令 | 用途 |
| --- | --- |
| `make test` | 运行离线单元测试 |
| `make phone-check` | 检查主程序内置的四款应用和操作流程 |
| `make phone-preview` | 生成手机页面的本地预览 |
| `make phone` | 单独编译四款手机应用 |

构建参数可对照 [GitHub Actions 工作流](../.github/workflows/build-ps5.yml)。依赖和素材的来源见[第三方说明](THIRD_PARTY.md)。
