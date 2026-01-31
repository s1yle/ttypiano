#include <SDL2/SDL.h>
#include <cmath>   // 正弦波sin()、幂运算pow()，用于音高和波形生成
#include <cstdint> // 固定位宽整型，保证PCM数据类型统一
#include <iostream>
#include <string>

// ===================== 音频基础配置（固定参数，无需修改）=====================
const int SAMPLE_RATE = 44100;    // 标准采样率：每秒44100个音频采样点
const int BITS_PER_SAMPLE = 16;   // 16位有符号整型PCM（SDL2主流格式）
const int CHANNELS = 1;           // 单声道（简单高效，纯音无需立体声）
const int BUFFER_SIZE = 1024;     // SDL音频缓冲区大小（适中值，兼顾延迟和流畅）
const float VOLUME = 0.5f;       // 音量系数（0~1，避免采样值超出范围导致失真）
const int MAX_16BIT = 32767;     // 16位有符号整型最大值（最小值-32768）

// ===================== 标准音高频率（中音区C4-B4，十二平均律，A4=440Hz）=====================
// 对应键盘：c(Do)、d(Re)、e(Mi)、f(Fa)、g(Sol)、a(La)、b(Si)
const float FREQ_C = 261.63f; // C4 中央C（简谱1）
const float FREQ_D = 293.66f; // D4（简谱2）
const float FREQ_E = 329.63f; // E4（简谱3）
const float FREQ_F = 349.23f; // F4（简谱4）
const float FREQ_G = 392.00f; // G4（简谱5）
const float FREQ_A = 440.00f; // A4（简谱6，基准音）
const float FREQ_B = 493.88f; // B4（简谱7）

// ===================== 全局音频状态（供回调函数访问，记录当前播放状态）=====================
float g_current_freq = 0.0f;   // 当前播放频率（0=静音）
double g_phase = 0.0;          // 正弦波相位（累积值，保证音频连续无卡顿）
const double TWO_PI = 2 * M_PI; // 2π，正弦波周期常量

// ===================== SDL音频回调函数（SDL自动调用，填充PCM数据）=====================
// 函数签名必须匹配SDL要求：void (*SDL_AudioCallback)(void*, Uint8*, int)
// 参数说明：
//   userdata：自定义数据（本次未使用，传NULL）
//   stream：SDL音频缓冲区，需填充PCM数据
//   len：缓冲区长度（字节数）
void audioCallback(void* userdata, Uint8* stream, int len) {
    // 转换缓冲区类型：Uint8* → int16_t*（16位有符号整型，对应我们的PCM格式）
    int16_t* pcm_buffer = reinterpret_cast<int16_t*>(stream);
    // 计算需要生成的采样点数量：总字节数 / 每个采样点字节数（16位=2字节）
    int sample_count = len / sizeof(int16_t);

    // 无频率（静音）：填充0，直接返回
    if (g_current_freq <= 0.0f) {
        SDL_memset(pcm_buffer, 0, len); // 内存置0，SDL内置函数，高效
        return;
    }

    // 实时生成正弦波PCM数据，填充缓冲区
    for (int i = 0; i < sample_count; ++i) {
        // 1. 计算当前采样点的正弦波值（范围-1~1）
        float sin_val = sin(g_phase);
        // 2. 映射到16位有符号整型范围，乘以音量避免失真
        int16_t pcm_val = static_cast<int16_t>(sin_val * MAX_16BIT * VOLUME);
        // 3. 填充到PCM缓冲区
        pcm_buffer[i] = pcm_val;

        // 4. 更新相位（核心：保证波形连续，避免播放卡顿）
        // 相位增量 = 2π * 频率 / 采样率 → 每秒累积对应频率的周期
        g_phase += TWO_PI * g_current_freq / SAMPLE_RATE;
        // 相位取模2π，避免数值过大（不影响结果，仅节省内存）
        if (g_phase > TWO_PI) {
            g_phase -= TWO_PI;
        }
    }
}

// ===================== 主函数（初始化SDL、事件循环、按键绑定）=====================
int main(int argc, char* argv[]) {
    // 1. 初始化SDL音频子系统（仅初始化音频，节省资源）
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO) < 0) {
        SDL_Log("SDL初始化失败：%s", SDL_GetError());
        return -1;
    }
    SDL_Log("SDL音频子系统初始化成功");

    SDL_Window* window = SDL_CreateWindow("ttypiano", 
                        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                        800, 600, SDL_WINDOW_ALLOW_HIGHDPI);

    // 2. 配置SDL音频参数
    SDL_AudioSpec want_spec, have_spec;
    SDL_memset(&want_spec, 0, sizeof(want_spec)); // 初始化结构体为0
    want_spec.freq = SAMPLE_RATE;                // 采样率
    want_spec.format = AUDIO_S16SYS;             // 16位有符号整型（系统字节序，跨平台）
    want_spec.channels = CHANNELS;               // 单声道
    want_spec.samples = BUFFER_SIZE;             // 缓冲区采样点数量
    want_spec.callback = audioCallback;          // 绑定音频回调函数
    want_spec.userdata = NULL;                   // 自定义数据（本次未使用）

    int count = SDL_GetNumAudioDevices(0);
    for (int i = 0 ;i < count ; i++) {
        std::cout << "Audio device " << i << " : " << SDL_GetAudioDeviceName(i, 0) << "\n";
    }

    // 3. 打开SDL音频设备（SDL会根据want_spec匹配硬件，返回实际参数have_spec）
    SDL_AudioDeviceID audio_dev = SDL_OpenAudioDevice(
        NULL,               // 音频设备名（NULL=使用默认设备）
        0,                  // 0=播放设备，1=录音设备
        &want_spec,         // 期望的音频参数
        &have_spec,         // 实际的音频参数
        SDL_AUDIO_ALLOW_FREQUENCY_CHANGE // 允许SDL调整频率（兼容不同硬件）
    );
    if (audio_dev == 0) {
        SDL_Log("打开音频设备失败：%s", SDL_GetError());
        SDL_Quit();
        return -1;
    }
    // 检查实际参数是否与期望一致（关键：避免格式不匹配）
    if (have_spec.format != want_spec.format || have_spec.channels != want_spec.channels) {
        SDL_Log("音频设备不支持期望的参数，实际格式：%d，声道：%d", have_spec.format, have_spec.channels);
        SDL_CloseAudioDevice(audio_dev);
        SDL_Quit();
        return -1;
    }
    SDL_Log("音频设备打开成功，开始播放（按c/d/e/f/g/a/b，ESC退出）");

    // 4. 取消音频暂停（SDL默认打开后暂停，需手动开启）
    SDL_PauseAudioDevice(audio_dev, 0);

    // 5. 事件循环（监听键盘按键、退出事件）
    bool running = true;
    SDL_Event event;
    while (running) {
        // 处理所有待处理事件
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                // 窗口关闭事件（点击右上角×）
                case SDL_QUIT:
                    running = false;
                    std::cout << "ESC按下，程序准备退出\n";
                    break;
                // 键盘按下事件
                case SDL_KEYDOWN:
                    switch (event.key.keysym.sym) {
                        case SDLK_ESCAPE: 
                        {    
                            running = false; 
                            std::cout << "ESC按下，程序准备退出\n";
                            break; // ESC键退出
                        }
                        case SDLK_c: g_current_freq = FREQ_C; break; // c → Do
                        case SDLK_d: g_current_freq = FREQ_D; break; // d → Re
                        case SDLK_e: g_current_freq = FREQ_E; break; // e → Mi
                        case SDLK_f: g_current_freq = FREQ_F; break; // f → Fa
                        case SDLK_g: g_current_freq = FREQ_G; break; // g → Sol
                        case SDLK_a: g_current_freq = FREQ_A; break; // a → La
                        case SDLK_b: g_current_freq = FREQ_B; break; // b → Si
                        default: break;
                    }
                    break;
                // 键盘松开事件（停止播放，置为静音）
                case SDL_KEYUP:
                    switch (event.key.keysym.sym) {
                        case SDLK_c:
                        case SDLK_d:
                        case SDLK_e:
                        case SDLK_f:
                        case SDLK_g:
                        case SDLK_a:
                        case SDLK_b:
                            g_current_freq = 0.0f; // 频率置0，回调函数填充静音
                            g_phase = 0.0;         // 重置相位，下次播放从头开始
                            break;
                        default: break;
                    }
                    break;
                default: break;
            }
        }
        // 短暂延迟，降低CPU占用
        // SDL_Delay(1);
    }

    // 6. 资源清理（必须执行，避免内存泄漏）
    g_current_freq = 0.0f;
    SDL_PauseAudioDevice(audio_dev, 1); // 暂停音频
    SDL_CloseAudioDevice(audio_dev);    // 关闭音频设备
    SDL_Quit();                         // 退出SDL
    SDL_Log("程序正常退出");

    return 0;
}
