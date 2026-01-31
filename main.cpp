#include <SDL2/SDL.h>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <cstdlib>

// 音频基础配置（已优化：1024缓冲区，低延迟）
const int SAMPLE_RATE = 44100;
const int BITS_PER_SAMPLE = 16;
const int CHANNELS = 1;
const int BUFFER_SIZE = 1024;
const float VOLUME = 0.5f;
const int MAX_16BIT = 32767;

// 标准音高频率
const float FREQ_C = 261.63f;
const float FREQ_D = 293.66f;
const float FREQ_E = 329.63f;
const float FREQ_F = 349.23f;
const float FREQ_G = 392.00f;
const float FREQ_A = 440.00f;
const float FREQ_B = 493.88f;

// 全局音频状态（加volatile+互斥锁，线程安全）
volatile float g_current_freq = 0.0f;
volatile double g_phase = 0.0;
const double TWO_PI = 2 * M_PI;
SDL_mutex* g_audio_mutex = nullptr;

// 音频回调函数（无修改，保持原有优化）
void audioCallback(void* userdata, Uint8* stream, int len) {
    int16_t* pcm_buffer = reinterpret_cast<int16_t*>(stream);
    int sample_count = len / sizeof(int16_t);

    SDL_LockMutex(g_audio_mutex);
    float current_freq = g_current_freq;
    SDL_UnlockMutex(g_audio_mutex);

    if (current_freq <= 0.0f) {
        SDL_memset(pcm_buffer, 0, len);
        return;
    }

    double phase_step = TWO_PI * current_freq / SAMPLE_RATE;
    for (int i = 0; i < sample_count; ++i) {
        SDL_LockMutex(g_audio_mutex);
        float sin_val = sin(g_phase);
        g_phase += phase_step;
        if (g_phase > TWO_PI) g_phase -= TWO_PI;
        SDL_UnlockMutex(g_audio_mutex);

        int16_t pcm_val = static_cast<int16_t>(sin_val * MAX_16BIT * VOLUME);
        pcm_buffer[i] = pcm_val;
    }
}

int main(int argc, char* argv[]) {
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO) < 0) {
        SDL_Log("SDL初始化失败：%s", SDL_GetError());
        return -1;
    }
    SDL_Log("SDL音频+事件子系统初始化成功");

    SDL_CreateWindow("ttypiano", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                    800, 500, SDL_WINDOW_ALLOW_HIGHDPI);

    // 初始化互斥锁
    g_audio_mutex = SDL_CreateMutex();
    if (g_audio_mutex == nullptr) {
        SDL_Log("互斥锁初始化失败：%s", SDL_GetError());
        SDL_Quit();
        return -1;
    }

    // 配置音频参数
    SDL_AudioSpec want_spec, have_spec;
    SDL_memset(&want_spec, 0, sizeof(want_spec));
    want_spec.freq = SAMPLE_RATE;
    want_spec.format = AUDIO_S16SYS;
    want_spec.channels = CHANNELS;
    want_spec.samples = BUFFER_SIZE;
    want_spec.callback = audioCallback;
    want_spec.userdata = NULL;

    // 遍历音频设备
    int dev_count = SDL_GetNumAudioDevices(0);
    if (dev_count == 0) {
        SDL_Log("未检测到可用音频设备！");
        SDL_DestroyMutex(g_audio_mutex);
        SDL_Quit();
        return -1;
    }
    for (int i = 0; i < dev_count; ++i) {
        std::cout << "可用音频设备 " << i << " : " << SDL_GetAudioDeviceName(i, 0) << "\n";
    }

    // 打开音频设备
    char *dev_name;
    int GetInfo = SDL_GetDefaultAudioInfo(&dev_name, NULL, 0);

    if(GetInfo != 0) {
        // non success (err)
        SDL_LogError(SDL_LOG_CATEGORY_ERROR, "加载默认音频设备信息失败！");
        dev_name = NULL;
    } else {
        SDL_Log("加载默认音频设备信息成功！");
    }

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
        SDL_Quit();
        return -1;
    }
    SDL_Log("音频设备打开成功：%s，实际采样率：%d，缓冲区：%d采样点",
            dev_name, have_spec.freq, have_spec.samples);
    SDL_free(dev_name);  //清空指针
    SDL_Log("操作提示：点击终端激活焦点，按c/d/e/f/g/a/b播放（长按无停顿），ESC退出\n");

    // 开始播放
    SDL_PauseAudioDevice(audio_dev, 0);

    // ==============================================
    // 核心修改：替换事件循环为「实时键盘状态查询」
    // 放弃SDL_KEYDOWN/KEYUP，改用SDL_GetKeyboardState
    // ==============================================
    bool running = true;
    SDL_Event event;
    const Uint8* key_state = nullptr; // 键盘状态数组指针
    float last_freq = 0.0f;           // 记录上一帧的频率，避免重复设置（优化）

    while (running) {
        // 1. 处理窗口关闭等基础事件（仅保留SDL_QUIT，放弃KEYDOWN/KEYUP）
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = false;
                std::cout << "\n检测到窗口关闭，程序退出\n";
            }
        }

        // 2. 主动泵事件，刷新键盘状态（必须调用，否则key_state不更新）
        SDL_PumpEvents();
        // 3. 获取实时键盘状态数组（一次获取，全程使用，无需重复创建）
        key_state = SDL_GetKeyboardState(NULL);

        // 4. 检测ESC键（退出程序），SDL_SCANCODE_ESCAPE是ESC的扫描码
        if (key_state[SDL_SCANCODE_ESCAPE]) {
            running = false;
            std::cout << "\nESC按下，程序退出\n";
        }

        // 5. 实时检测c/d/e/f/g/a/b按键状态，设置对应频率
        float current_freq = 0.0f;
        if (key_state[SDL_SCANCODE_C]) current_freq = FREQ_C;
        else if (key_state[SDL_SCANCODE_D]) current_freq = FREQ_D;
        else if (key_state[SDL_SCANCODE_E]) current_freq = FREQ_E;
        else if (key_state[SDL_SCANCODE_F]) current_freq = FREQ_F;
        else if (key_state[SDL_SCANCODE_G]) current_freq = FREQ_G;
        else if (key_state[SDL_SCANCODE_A]) current_freq = FREQ_A;
        else if (key_state[SDL_SCANCODE_B]) current_freq = FREQ_B;

        // 6. 优化：仅当频率变化时，才加锁修改全局变量（减少锁竞争，提升性能）
        if (current_freq != last_freq) {
            SDL_LockMutex(g_audio_mutex);
            g_current_freq = current_freq;
            // 仅当从静音→播放时，重置相位（避免杂音），播放中切换频率不重置
            if (last_freq <= 0.0f && current_freq > 0.0f) {
                g_phase = 0.0;
                std::cout << "按下按键 → 播放：" << current_freq << "Hz（长按无停顿）\n";
            }
            // 当从播放→静音时，提示停止
            else if (last_freq > 0.0f && current_freq <= 0.0f) {
                std::cout << "松开按键 → 停止播放\n";
            }
            SDL_UnlockMutex(g_audio_mutex);
            last_freq = current_freq; // 更新上一帧频率
        }

        // 短暂微延迟（1ms），降低CPU占用，不影响实时性
        SDL_Delay(1);
    }

    // 资源清理（无修改，保持原有逻辑）
    g_current_freq = 0.0f;
    SDL_PauseAudioDevice(audio_dev, 1);
    SDL_CloseAudioDevice(audio_dev);
    SDL_DestroyMutex(g_audio_mutex);
    SDL_Quit();
    SDL_Log("程序正常退出");

    return 0;
}