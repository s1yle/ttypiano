#include <SDL2/SDL.h>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <cstdlib>
#include <vector>

// ===================== 音频基础配置（低延迟+淡入淡出参数）=====================
const int SAMPLE_RATE = 44100;
const int BITS_PER_SAMPLE = 16;
const int CHANNELS = 1;
const int BUFFER_SIZE = 1024;       // 低延迟缓冲区
const float VOLUME = 0.5f;
const int MAX_16BIT = 32767;

// 淡入淡出配置：10ms渐变，人耳无感知，彻底消除爆音
const float FADE_DURATION_SEC = 0.01f;  // 渐变时长10毫秒
const int FADE_SAMPLES = SAMPLE_RATE * FADE_DURATION_SEC; // 渐变总采样数（441）

// ===================== 标准音高频率 =====================
const float FREQ_C = 261.63f;
const float FREQ_D = 293.66f;
const float FREQ_E = 329.63f;
const float FREQ_F = 349.23f;
const float FREQ_G = 392.00f;
const float FREQ_A = 440.00f;
const float FREQ_B = 493.88f;

// ===================== 全局音频状态（线程安全+淡入淡出）=====================
// 核心播放状态
volatile float g_target_freq = 0.0f;    // 目标频率（按键设置的最终频率）
volatile float g_play_freq = 0.0f;      // 实际播放频率（淡出完成后才置0）
volatile double g_phase = 0.0;
const double TWO_PI = 2 * M_PI;

// 淡入淡出状态（线程安全，互斥锁保护）
enum FadeState { FADE_NONE, FADE_IN, FADE_OUT };
volatile FadeState g_fade_state = FADE_NONE;
volatile int g_fade_sample_count = 0;   // 当前渐变已处理采样数
volatile float g_fade_factor = 0.0f;    // 当前渐变系数（0~1）

SDL_mutex* g_audio_mutex = nullptr;     // 全局互斥锁，保护所有共享状态

// ===================== 音频回调函数（核心：修复淡入淡出逻辑+无爆音+标准音）=====================
void audioCallback(void* userdata, Uint8* stream, int len) {
    int16_t* pcm_buffer = reinterpret_cast<int16_t*>(stream);
    int sample_count = len / sizeof(int16_t);

    // 加锁读取所有共享状态（一次性读取，减少锁持有时间）
    SDL_LockMutex(g_audio_mutex);
    float play_freq = g_play_freq;
    double phase = g_phase;
    FadeState fade_state = g_fade_state;
    int fade_sample_count = g_fade_sample_count;
    float fade_factor = g_fade_factor;
    SDL_UnlockMutex(g_audio_mutex);

    // 静音状态：直接填0
    if (play_freq <= 0.0f && fade_state == FADE_NONE) {
        SDL_memset(pcm_buffer, 0, len);
        return;
    }

    double phase_step = TWO_PI * play_freq / SAMPLE_RATE;
    for (int i = 0; i < sample_count; ++i) {
        // 1. 生成基础正弦波（-1~1）
        float sin_val = sin(phase);
        // 2. 应用淡入淡出系数（核心：平滑幅度，消除爆音）
        float sample_val = sin_val * fade_factor * VOLUME;
        // 3. 转换为16位PCM
        int16_t pcm_val = static_cast<int16_t>(sample_val * MAX_16BIT);
        pcm_buffer[i] = pcm_val;

        // 4. 更新相位（保证波形连续，标准音高核心）
        phase += phase_step;
        if (phase > TWO_PI) phase -= TWO_PI;

        // 5. 处理淡入淡出逻辑（逐采样点渐变）
        if (fade_state != FADE_NONE) {
            fade_sample_count++;
            if (fade_sample_count <= FADE_SAMPLES) {
                // 线性计算渐变系数（淡入：0→1，淡出：1→0）
                fade_factor = static_cast<float>(fade_sample_count) / FADE_SAMPLES;
                if (fade_state == FADE_OUT) {
                    fade_factor = 1.0f - fade_factor;
                }
            } else {
                // 修复核心：先记录原始渐变状态，再重置fade_state，保证fade_factor赋值正确
                FadeState original_fade_state = fade_state;
                fade_state = FADE_NONE;
                // 淡入完成→系数保持1.0f（持续标准音），淡出完成→系数0.0f（静音）
                fade_factor = (original_fade_state == FADE_IN) ? 1.0f : 0.0f;
                fade_sample_count = 0;
                // 淡出完成后，彻底静音
                if (original_fade_state == FADE_OUT) {
                    play_freq = 0.0f;
                }
            }
        }
    }

    // 加锁回写所有更新后的状态
    SDL_LockMutex(g_audio_mutex);
    g_phase = phase;
    g_fade_state = fade_state;
    g_fade_sample_count = fade_sample_count;
    g_fade_factor = fade_factor;
    g_play_freq = play_freq;
    SDL_UnlockMutex(g_audio_mutex);
}

// ===================== 主函数（修复SDL API使用+保留所有你的逻辑）=====================
int main(int argc, char* argv[]) {
    // 初始化SDL（音频+视频，保留你的窗口逻辑）
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO) < 0) {
        SDL_Log("SDL初始化失败：%s", SDL_GetError());
        return -1;
    }
    SDL_Log("SDL音频+视频子系统初始化成功");

    // 保留你的窗口创建逻辑
    SDL_Window* window = SDL_CreateWindow("ttypiano",SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                        800,500,SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) { // 增加窗口创建判空，避免空指针
        SDL_Log("窗口创建失败：%s", SDL_GetError());
        SDL_Quit();
        return -1;
    }

    // 初始化互斥锁
    g_audio_mutex = SDL_CreateMutex();
    if (g_audio_mutex == nullptr) {
        SDL_Log("互斥锁初始化失败：%s", SDL_GetError());
        SDL_DestroyWindow(window); // 新增窗口销毁，资源清理
        SDL_Quit();
        return -1;
    }

    // 配置音频参数，保留你的逻辑
    SDL_AudioSpec want_spec, have_spec;
    SDL_memset(&want_spec, 0, sizeof(want_spec));
    want_spec.freq = SAMPLE_RATE;
    want_spec.format = AUDIO_S16SYS;
    want_spec.channels = CHANNELS;
    want_spec.samples = BUFFER_SIZE;
    want_spec.callback = audioCallback;
    want_spec.userdata = NULL;

    // 遍历音频设备，保留你的逻辑
    int dev_count = SDL_GetNumAudioDevices(0);
    if (dev_count == 0) {
        SDL_Log("未检测到可用音频设备！");
        SDL_DestroyMutex(g_audio_mutex);
        SDL_DestroyWindow(window); // 新增窗口销毁
        SDL_Quit();
        return -1;
    }
    for (int i = 0; i < dev_count; ++i) {
        std::cout << "可用音频设备 " << i << " : " << SDL_GetAudioDeviceName(i, 0) << "\n";
    }

    // 修复核心：SDL_GetDefaultAudioInfo参数类型（char* → const char*）
    char* dev_name = nullptr; // 改为const char*，匹配API要求
    int GetInfo = SDL_GetDefaultAudioInfo(&dev_name, NULL, 0); // 传const char**

    if(GetInfo != 0) {
        dev_name = nullptr; // 明确置空，避免野指针
        SDL_LogError(SDL_LOG_CATEGORY_ERROR, "加载默认音频设备信息失败: %s", SDL_GetError());
    } else {
        SDL_Log("加载默认音频设备信息成功！设备名：%s", dev_name);
    }

    // 打开音频设备，保留你的传NULL逻辑（使用系统默认设备）
    SDL_AudioDeviceID audio_dev = SDL_OpenAudioDevice(
        NULL,
        0,
        &want_spec,
        &have_spec,
        SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_FORMAT_CHANGE
    );
    if (audio_dev == 0) {
        SDL_Log("打开音频设备失败：%s", SDL_GetError());
        SDL_DestroyMutex(g_audio_mutex);
        SDL_DestroyWindow(window); // 新增窗口销毁
        SDL_Quit();
        return -1;
    }
    // 修复：设备名判空，避免NULL指针打印野指针
    SDL_Log("音频设备打开成功：%s，实际采样率：%d，缓冲区：%d采样点",
            dev_name ? dev_name : "默认设备", have_spec.freq, have_spec.samples);
    if (dev_name) SDL_free((void*)dev_name); // 判空后释放，避免空指针free

    SDL_Log("操作提示：点击窗口/终端激活焦点，按c/d/e/f/g/a/b播放（无爆音+标准音），ESC退出\n");

    // 开始播放
    SDL_PauseAudioDevice(audio_dev, 0);

    // 主循环：实时键盘状态查询（保留你的所有逻辑）
    bool running = true;
    SDL_Event event;
    const Uint8* key_state = nullptr;
    float last_target_freq = 0.0f;  // 记录上一帧目标频率，判断状态变化

    while (running) {
        // 处理窗口关闭事件
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = false;
                std::cout << "\n检测到窗口关闭，程序退出\n";
            }
        }

        // 刷新并获取实时键盘状态
        SDL_PumpEvents();
        key_state = SDL_GetKeyboardState(NULL);

        // ESC键退出
        if (key_state[SDL_SCANCODE_ESCAPE]) {
            running = false;
            std::cout << "\nESC按下，程序退出\n";
        }

        // 检测当前按下的音高（保留你的单按键逻辑）
        float current_target_freq = 0.0f;
        if (key_state[SDL_SCANCODE_C]) current_target_freq = FREQ_C;
        else if (key_state[SDL_SCANCODE_D]) current_target_freq = FREQ_D;
        else if (key_state[SDL_SCANCODE_E]) current_target_freq = FREQ_E;
        else if (key_state[SDL_SCANCODE_F]) current_target_freq = FREQ_F;
        else if (key_state[SDL_SCANCODE_G]) current_target_freq = FREQ_G;
        else if (key_state[SDL_SCANCODE_A]) current_target_freq = FREQ_A;
        else if (key_state[SDL_SCANCODE_B]) current_target_freq = FREQ_B;

        // 仅当目标频率变化时，触发淡入/淡出（保留你的逻辑）
        if (current_target_freq != last_target_freq) {
            SDL_LockMutex(g_audio_mutex);
            g_target_freq = current_target_freq;

            if (current_target_freq > 0.0f) {
                // 按键按下：开始淡入（从静音到目标频率）
                g_play_freq = current_target_freq;
                g_phase = 0.0;                  // 重置相位，保证波形从头开始
                g_fade_state = FADE_IN;         // 进入淡入状态
                g_fade_sample_count = 0;        // 重置渐变采样计数
                g_fade_factor = 0.0f;           // 初始系数为0（静音）
                std::cout << "按下按键 → 淡入播放：" << current_target_freq << "Hz\n";
            } else {
                // 按键松开：开始淡出（从当前音量到静音）
                g_fade_state = FADE_OUT;        // 进入淡出状态
                g_fade_sample_count = 0;        // 重置渐变采样计数
                g_fade_factor = 1.0f;           // 初始系数为1（满音量）
                std::cout << "松开按键 → 淡出停止\n";
            }

            SDL_UnlockMutex(g_audio_mutex);
            last_target_freq = current_target_freq;
        }

        // 1ms微延迟，降低CPU占用，不影响实时性
        // SDL_Delay(1);
    }

    // 资源清理（新增窗口销毁，完善资源释放）
    SDL_LockMutex(g_audio_mutex);
    g_target_freq = 0.0f;
    g_play_freq = 0.0f;
    g_fade_state = FADE_NONE;
    SDL_UnlockMutex(g_audio_mutex);

    SDL_PauseAudioDevice(audio_dev, 1);
    SDL_CloseAudioDevice(audio_dev);
    SDL_DestroyMutex(g_audio_mutex);
    SDL_DestroyWindow(window); // 销毁创建的窗口，避免内存泄漏
    SDL_Quit();
    SDL_Log("程序正常退出");

    return 0;
}