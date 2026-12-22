# SmartFillHMI v0.11.1 工程交接

本包以原项目的 assets、bin、src、tests 和根目录 SmartFillHMI.pro 布局组织。收取整个 SmartFillHMI 文件夹后可直接在 Qt Creator 配置自己的开发环境。

## 打开并配置

1. 从 Qt Creator 的“文件 → 打开文件或项目”选中 SmartFillHMI.pro。
2. 选中本机已安装的 Qt Desktop 构建套件。如果仍显示 Configure Project 页面，完成 Kit 选择。
3. Windows 当前验证环境为 Qt 6.12.0 MinGW 64-bit；银河麒麟目标为 Qt 5.12.12、GCC、x86_64。编译标准为 C++17。
4. 建议勾选 Shadow build，使调试构建目录与发布 bin 分开。按 Ctrl+B 构建，再 Ctrl+R 运行。Qt Creator 自动识别运行目标 SmartFillHMI。
5. Windows 的 CAM 解析软件与示例 IGS 存放在 bin/modules/model-parser，Windows 构建会把模块复制到构建目录对应位置。
6. 麒麟下点击“模型解析”即可通过现有 Wine 环境打开 CAM。Linux qmake 输出在项目 bin-linux/SmartFillHMI，CAM 位于同级 bin/modules/model-parser。详见麒麟模型解析适配说明。实际麒麟 Qt5.12 编译与启动需在目标设备确认。

## 直接运行和源码修改

- bin/启动上位机.cmd 可运行已部署的 Windows 版本。
- src/MainWindow.cpp 和 DashboardWorkflow.cpp 负责主界面及任务流程。
- src/CamPlan.cpp、CamPlanImport.cpp 负责 CAM 规划导入和坐标读取。
- src/BoardCanvas.cpp 负责轨迹绘图、喷嘴和埋件颜色。
- src/TcpDataClient.cpp、FillSimulationClient.cpp、EthernetProtocol.h、TcpIntegrationUi.cpp 负责 TCP 发送与双向仿真。
- 示例规划保留12.21原目录的三点、手动规划及相关文件。
- docs/相对0.7.2主程序_源码改动.diff 便于核对功能源码修改。
- Windows 下位机仿真程序位于[仓库根目录下的 Lower 文件夹](../../下位机仿真软件12.21/Lower)。

Qt Creator 将根据新机器的 Qt Kit 生成配置 .user 文件和 build 目录。原工程旧版本的 Git 元数据、IDE 私人配置和过期构建缓存未打入交接包。根目录保留 .gitignore 和 .gitattributes。
