#include <SDL2/SDL.h>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <cstdlib>
#include <vector>

// ===================== 音频基础配置（完全保留）=====================
const int SAMPLE_RATE = 44100;
const int BITS_PER_SAMPLE = 16;
const int CHANNELS = 1;
const int BUFFER_SIZE = 1024;       // 低延迟缓冲区
const float VOLUME = 0.5f;
const int MAX_16BIT = 32767;

// 淡入淡出配置（完全保留）
const float FADE_DURATION_SEC = 0.01f;  // 渐变时长10毫秒
const int FADE_SAMPLES = SAMPLE_RATE * FADE_DURATION_SEC; // 渐变总采样数（441）

// ===================== 标准音高频率（完全保留）=====================
const float FREQ_C = 261.63f;
const float FREQ_D = 293.66f;
const float FREQ_E = 329.63f;
const float FREQ_F = 349.23f;
const float FREQ_G = 392.00f;
const float FREQ_A = 440.00f;
const float FREQ_B = 493.88f;

// ===================== 基础枚举与结构体（完全保留）=====================
enum FadeState { FADE_NONE, FADE_IN, FADE_OUT };
typedef struct {
    float freq;               // 音高频率（0=静音）
    double phase;             // 相位（保证波形连续）
    FadeState fade_state;     // 淡入/淡出/无渐变状态
    int fade_sample_count;    // 渐变已处理采样数
    float fade_factor;        // 渐变系数（0~1）
} NoteState;

// ===================== 全局音频状态（完全保留）=====================
const double TWO_PI = 2 * M_PI;
SDL_mutex* g_audio_mutex = nullptr;
volatile NoteState g_old_note = {0.0f, 0.0, FADE_NONE, 0, 0.0f};
volatile NoteState g_new_note = {0.0f, 0.0, FADE_NONE, 0, 0.0f};

// ===================== 音频回调函数（仅修复3个核心错误，其余完全保留）=====================
void audioCallback(void* userdata, Uint8* stream, int len) {
    int16_t* pcm_buffer = reinterpret_cast<int16_t*>(stream);
    int sample_count = len / sizeof(int16_t);
    SDL_memset(pcm_buffer, 0, len);

    // 加锁读取状态（完全保留）
    SDL_LockMutex(g_audio_mutex);
    NoteState old_note = *(NoteState*)&g_old_note;
    NoteState new_note = *(NoteState*)&g_new_note;
    SDL_UnlockMutex(g_audio_mutex);

    // 快速静音判断（完全保留）
    if ((old_note.freq <= 0.0f && old_note.fade_state == FADE_NONE) &&
        (new_note.freq <= 0.0f && new_note.fade_state == FADE_NONE)) {
        return;
    }

    // 预计算相位步长（完全保留）
    double old_phase_step = old_note.freq > 0.0f ? (TWO_PI * old_note.freq / SAMPLE_RATE) : 0.0;
    double new_phase_step = new_note.freq > 0.0f ? (TWO_PI * new_note.freq / SAMPLE_RATE) : 0.0;

    // 逐采样点处理（完全保留原有计算，仅移除内部状态升级）
    for (int i = 0; i < sample_count; ++i) {
        float old_sample = 0.0f;
        float new_sample = 0.0f;

        // 旧音处理（完全保留）
        if (old_note.freq > 0.0f) {
            old_sample = sin(old_note.phase) * old_note.fade_factor * VOLUME;
            old_note.phase += old_phase_step;
            if (old_note.phase > TWO_PI) old_note.phase -= TWO_PI;
        }

        // 新音处理（完全保留）
        if (new_note.freq > 0.0f) {
            new_sample = sin(new_note.phase) * new_note.fade_factor * VOLUME;
            new_note.phase += new_phase_step;
            if (new_note.phase > TWO_PI) new_note.phase -= TWO_PI;
        }

        // 双音叠加+归一化（完全保留）
        float mix_sample = (old_sample + new_sample) / 2.0f;
        int16_t pcm_val = static_cast<int16_t>(mix_sample * MAX_16BIT);
        if (pcm_val > MAX_16BIT) pcm_val = MAX_16BIT;
        if (pcm_val < -MAX_16BIT - 1) pcm_val = -MAX_16BIT - 1;
        pcm_buffer[i] = pcm_val;

        // 修复1：旧音渐变完成逻辑（先判断FADE_OUT再重置状态，确保freq正确置0）
        if (old_note.fade_state != FADE_NONE) {
            old_note.fade_sample_count++;
            if (old_note.fade_sample_count <= FADE_SAMPLES) {
                old_note.fade_factor = static_cast<float>(old_note.fade_sample_count) / FADE_SAMPLES;
                if (old_note.fade_state == FADE_OUT) old_note.fade_factor = 1.0f - old_note.fade_factor;
            } else {
                // 核心修正：先判断是否是淡出，再重置状态，保证freq置0条件成立
                bool is_fade_out = (old_note.fade_state == FADE_OUT);
                old_note.fade_state = FADE_NONE;
                old_note.fade_sample_count = 0;
                if (is_fade_out) {
                    old_note.freq = 0.0f;    // 淡出完成，正确置0静音
                    old_note.fade_factor = 0.0f;
                } else {
                    old_note.fade_factor = 1.0f; // 淡入完成，保持满音量
                }
            }
        }

        // 修复2：新音渐变完成逻辑（同旧音，先判断再重置）
        if (new_note.fade_state != FADE_NONE) {
            new_note.fade_sample_count++;
            if (new_note.fade_sample_count <= FADE_SAMPLES) {
                new_note.fade_factor = static_cast<float>(new_note.fade_sample_count) / FADE_SAMPLES;
                if (new_note.fade_state == FADE_OUT) new_note.fade_factor = 1.0f - new_note.fade_factor;
            } else {
                // 核心修正：先判断状态类型，再重置
                bool is_fade_out = (new_note.fade_state == FADE_OUT);
                new_note.fade_state = FADE_NONE;
                new_note.fade_sample_count = 0;
                if (is_fade_out) {
                    new_note.freq = 0.0f;
                    new_note.fade_factor = 0.0f;
                } else {
                    new_note.fade_factor = 1.0f;
                }
            }
        }
    }

    // 修复3：状态升级移到循环外（关键！确保淡入/淡出完全完成后再升级，避免渐变中断）
    if (old_note.freq <= 0.0f && new_note.freq > 0.0f && new_note.fade_state == FADE_NONE) {
        old_note = new_note;
        new_note = {0.0f, 0.0, FADE_NONE, 0, 0.0f};
    }

    // 加锁回写状态（完全保留）
    SDL_LockMutex(g_audio_mutex);
    *(NoteState*)&g_old_note = old_note;
    *(NoteState*)&g_new_note = new_note;
    SDL_UnlockMutex(g_audio_mutex);
}

// ===================== 主函数（完全保留，无任何修改）=====================
int main(int argc, char* argv[]) {
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO) < 0) {
        SDL_Log("SDL初始化失败：%s", SDL_GetError());
        return -1;
    }
    SDL_Log("SDL音频+视频子系统初始化成功");

    SDL_Window* window = SDL_CreateWindow("ttypiano",SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                        800,500,SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) {
        SDL_Log("窗口创建失败：%s", SDL_GetError());
        SDL_Quit();
        return -1;
    }

    g_audio_mutex = SDL_CreateMutex();
    if (g_audio_mutex == nullptr) {
        SDL_Log("互斥锁初始化失败：%s", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return -1;
    }

    SDL_AudioSpec want_spec, have_spec;
    SDL_memset(&want_spec, 0, sizeof(want_spec));
    want_spec.freq = SAMPLE_RATE;
    want_spec.format = AUDIO_S16SYS;
    want_spec.channels = CHANNELS;
    want_spec.samples = BUFFER_SIZE;
    want_spec.callback = audioCallback;
    want_spec.userdata = NULL;

    int dev_count = SDL_GetNumAudioDevices(0);
    if (dev_count == 0) {
        SDL_Log("未检测到可用音频设备！");
        SDL_DestroyMutex(g_audio_mutex);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return -1;
    }
    for (int i = 0; i < dev_count; ++i) {
        std::cout << "可用音频设备 " << i << " : " << SDL_GetAudioDeviceName(i, 0) << "\n";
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
        SDL_DestroyWindow(window);
        SDL_Quit();
        return -1;
    }

    SDL_Log("操作提示：点击窗口/终端激活焦点，按c/d/e/f/g/a/b播放，ESC退出\n");
    SDL_PauseAudioDevice(audio_dev, 0);

    bool running = true;
    SDL_Event event;
    const Uint8* key_state = nullptr;
    float last_target_freq = 0.0f;

    while (running) {
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = false;
                std::cout << "\n检测到窗口关闭，程序退出\n";
            }
        }

        SDL_PumpEvents();
        key_state = SDL_GetKeyboardState(NULL);

        if (key_state[SDL_SCANCODE_ESCAPE]) {
            running = false;
            std::cout << "\nESC按下，程序退出\n";
        }

        float current_target_freq = 0.0f;
        if (key_state[SDL_SCANCODE_C]) current_target_freq = FREQ_C;
        else if (key_state[SDL_SCANCODE_D]) current_target_freq = FREQ_D;
        else if (key_state[SDL_SCANCODE_E]) current_target_freq = FREQ_E;
        else if (key_state[SDL_SCANCODE_F]) current_target_freq = FREQ_F;
        else if (key_state[SDL_SCANCODE_G]) current_target_freq = FREQ_G;
        else if (key_state[SDL_SCANCODE_A]) current_target_freq = FREQ_A;
        else if (key_state[SDL_SCANCODE_B]) current_target_freq = FREQ_B;

        if (current_target_freq != last_target_freq) {
            SDL_LockMutex(g_audio_mutex);

            if (current_target_freq > 0.0f) {
                if (g_old_note.freq <= 0.0f) {
                    g_new_note.freq = current_target_freq;
                    g_new_note.phase = 0.0;
                    g_new_note.fade_state = FADE_IN;
                    g_new_note.fade_sample_count = 0;
                    g_new_note.fade_factor = 0.0f;
                    std::cout << "首次播放 → 淡入：" << current_target_freq << "Hz\n";
                } else {
                    g_old_note.fade_state = FADE_OUT;
                    g_old_note.fade_sample_count = 0;
                    g_old_note.fade_factor = 1.0f;

                    g_new_note.freq = current_target_freq;
                    g_new_note.phase = 0.0;
                    g_new_note.fade_state = FADE_IN;
                    g_new_note.fade_sample_count = 0;
                    g_new_note.fade_factor = 0.0f;
                    std::cout << "快速连按 → 交叉渐变：" << g_old_note.freq << "Hz淡出 → " << current_target_freq << "Hz淡入\n";
                }
            } else {
                g_old_note.fade_state = FADE_OUT;
                g_old_note.fade_sample_count = 0;
                g_old_note.fade_factor = 1.0f;
                std::cout << "松开按键 → 淡出停止：" << g_old_note.freq << "Hz\n";
            }

            SDL_UnlockMutex(g_audio_mutex);
            last_target_freq = current_target_freq;
        }

        SDL_Delay(1);
    }

    SDL_LockMutex(g_audio_mutex);
    g_old_note.freq = 0.0f;
    g_old_note.phase = 0.0;
    g_old_note.fade_state = FADE_NONE;
    g_old_note.fade_sample_count = 0;
    g_old_note.fade_factor = 0.0f;
    
    g_new_note.freq = 0.0f;
    g_new_note.phase = 0.0;
    g_new_note.fade_state = FADE_NONE;
    g_new_note.fade_sample_count = 0;
    g_new_note.fade_factor = 0.0f;
    SDL_UnlockMutex(g_audio_mutex);

    SDL_PauseAudioDevice(audio_dev, 1);
    SDL_CloseAudioDevice(audio_dev);
    SDL_DestroyMutex(g_audio_mutex);
    SDL_DestroyWindow(window);
    SDL_Quit();
    SDL_Log("程序正常退出");

    return 0;
}