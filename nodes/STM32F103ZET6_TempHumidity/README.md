# STM32F103ZET6 温湿度节点

节点经 RS485 从 Modbus RTU 传感器读取温湿度，通过 500 kbit/s 经典 CAN 向 STM32F407 网关主动上报。固件运行于 STM32F103ZET6，使用 STM32 HAL 和 FreeRTOS。

| 接口 | 配置 |
| --- | --- |
| CAN | PA11 RX、PA12 TX，外接 CAN 收发器 |
| RS485 | USART2，PA2 TX、PA3 RX，PD7 控制收发方向，9600 8N1 |
| Modbus | 从站 `0x01`，功能码 `0x03`，从 `0x0300` 起读两个寄存器 |
| 调试串口 | USART1，115200 8N1 |

默认每 3000 ms 采样，有效样本通过 `0x201` 上报。心跳 `0x101` 每 500 ms 发送。节点支持网关的 LED 控制和采样周期查询、设置命令。协议载荷、按键和总线接线见 [三板系统说明](../../docs/项目结项说明.md)。

在本目录运行 `python -m pip install -r scripts/requirements.txt`，再执行 `python scripts/build_eide.py`。按本机安装位置传入 `--toolchain`，生成的固件为 `build/Debug/STM32F103ZET6_HAL.hex`。也可在 VS Code 打开 `STM32F103ZET6_HAL.code-workspace`，或在 Keil 打开 `MDK-ARM/STM32F103ZET6_HAL.uvprojx` 后选择实际 ST-Link。
