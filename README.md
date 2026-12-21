# SmartFill 蜂窝填胶系统 v0.11.0

此版本包含上位机、配套下位机仿真和两份 CAM V3.0 示例规划。Windows 下完整解压仓库后，可分别启动两端做联调。

| 组件 | 入口 |
| --- | --- |
| Windows 上位机 | [SmartFillHMI/bin/启动上位机.cmd](SmartFillHMI/bin/启动上位机.cmd) |
| Windows 下位机仿真 | [下位机仿真软件12.21/Lower/启动下位机.cmd](下位机仿真软件12.21/Lower/启动下位机.cmd) |
| Qt Creator 上位机源码 | [SmartFillHMI/SmartFillHMI.pro](SmartFillHMI/SmartFillHMI.pro) |
| 示例规划 | [SmartFillHMI/示例规划](SmartFillHMI/示例规划) |

同机演示时，在下位机启动监听。上位机导入三点联调示例，在「TCP测试连接」选择双向仿真，填写 `127.0.0.1` 和下位机监听端口。显示「仿真就绪」后，在主监控底部启动任务。

本次增量、实测结果及设备接入范围见[修改说明](修改说明_v0.11.0.md)。完整操作见[联调使用说明](SmartFillHMI/docs/联调使用说明.md)。
