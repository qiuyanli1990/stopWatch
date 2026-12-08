# StopWatch 语音助手

[English](README.en.md) | 中文

基于 **M5Stack StopWatch C152（ESP32-S3R8）** 的 Agora 语音对话固件，使用 ESP-IDF 5.5.4，适配 466 × 466 圆形屏幕。

## 功能

- 屏幕 Wi-Fi 配网、断线重连。
- Bot Station 配对绑定，绑定后自动开始对话。
- RTC 双向语音、云端 3A（AEC / 降噪 / 自动增益）。
- 兔子动画、时钟、电量、音量和亮度调节。

## 构建与烧录（macOS）

需要 Xcode Command Line Tools（未安装时运行 `xcode-select --install`）。

```sh
brew install python cmake ninja
git clone https://github.com/qiuyanli1990/stopWatch.git
cd stopWatch
python3 scripts/bootstrap.py --install-idf
cp sdkconfig.local.example sdkconfig.local
bash scripts/idf.sh build
```

默认服务地址为 `https://botstation.agora.io/api`，设备型号为 `stopwatch`；需要更换时编辑 `sdkconfig.local`。Wi-Fi 可在设备屏幕上配置。

查看串口，将下面的示例端口替换为实际端口后烧录：

```sh
ls /dev/cu.*
bash scripts/idf.sh -p /dev/cu.usbmodemXXXX flash
```

固件输出：`build/stopwatch_mybot.bin`。烧录后若未启动，松开 BOOT 键并复位。启动后的 USB 串口可能变化，重新查看端口后读取日志：

```sh
bash scripts/idf.sh -p /dev/cu.usbmodemXXXX monitor --no-reset
```

## 使用

1. 开机后在屏幕配置 Wi-Fi。
2. 在 Bot Station 输入屏幕上的配对码，完成设备绑定。
3. 绑定后自动开始对话，屏幕上的 Start / Stop 控制开始和结束。
4. 黄色 A 键增加音量，蓝色 B 键降低音量。

## 音频与字幕

- G722，16 kHz，16-bit PCM，20 ms 音频帧。
- 云端 3A 使用麦克风与软件播放参考信号；本地麦克风采集增益为 0 dB。
- 字幕界面支持透明居中叠加；当前仅接入 RTC datastream，**RTM 字幕尚未接入**。

引脚和硬件配置见 [板级说明](docs/STOPWATCH_BOARD_PORT.md)，依赖及许可证见 [第三方说明](THIRD_PARTY.md)。
