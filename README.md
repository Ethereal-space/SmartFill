# SmartFill 蜂窝填胶系统 v0.11.1 麒麟 CAM 适配

本分支提供银河麒麟上位机源码、CAM V3.0 解析程序、示例规划和配套的 Windows 下位机仿真。麒麟端通过已有的 Wine 环境启动 CAM 解析程序。

在麒麟的 Qt Creator 中打开 `SmartFillHMI/SmartFillHMI.pro`，选择目标机器的 Qt 5.12.12 Kit。也可从 `SmartFillHMI` 目录执行以下命令，在本机编译并启动上位机。

```bash
bash build-kylin.sh
bash run-kylin.sh
```

编译输出位于 `SmartFillHMI/bin-linux/SmartFillHMI`。Wine 配置和 CAM 文件查找规则见[麒麟模型解析适配说明](SmartFillHMI/docs/麒麟模型解析适配说明.md)。随包的 Windows 上位机供 v0.11.0 仿真联调使用。

| 组件 | 入口 |
| --- | --- |
| Windows 上位机 | [SmartFillHMI/bin/启动上位机.cmd](SmartFillHMI/bin/启动上位机.cmd) |
| Windows 下位机仿真 | [下位机仿真软件12.21/Lower/启动下位机.cmd](下位机仿真软件12.21/Lower/启动下位机.cmd) |
| Qt Creator 上位机源码 | [SmartFillHMI/SmartFillHMI.pro](SmartFillHMI/SmartFillHMI.pro) |
| 示例规划 | [SmartFillHMI/示例规划](SmartFillHMI/示例规划) |

两台电脑联调时，在 Windows 下位机启动监听。在麒麟上位机导入三点联调示例，并在「TCP测试连接」填写下位机的 IPv4 地址和监听端口。显示「仿真就绪」后，在主监控底部启动任务。

v0.11.0 的功能变更和仿真结果见[历史修改说明](修改说明_v0.11.0.md)。完整操作见[联调使用说明](SmartFillHMI/docs/联调使用说明.md)。
