// Controle de Servo (SG90) com Joystick no Raspberry Pi Pico
// - Servo no GP2 (PWM a 50 Hz)
// - Joystick VRx no GP26 (ADC0): mapeia 0..4095 -> 0..180 graus
// - Joystick VRy no GP27 (ADC1): não usado aqui, mas inicializado (fácil estender)
// - Zona morta (deadzone) para reduzir tremedeira no centro
// - Suavização (filtro EMA) para movimento mais estável

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/adc.h"

// ==== Pinos ====
#define SERVO_PIN        2     // GP2 -> sinal do servo
#define JOY_VRX_GPIO     26    // GP26 -> ADC0
#define JOY_VRY_GPIO     27    // GP27 -> ADC1
#define JOY_VRX_ADC_CH   0
#define JOY_VRY_ADC_CH   1

// ==== Servo / PWM ====
#define SERVO_FREQ_HZ    50            // 50 Hz -> período 20 ms
#define SERVO_MIN_US     600.0f        // ~0°
#define SERVO_MAX_US     2600.0f       // ~180°
#define PWM_WRAP_US      20000         // 20 ms com tick em 1 us

// ==== Joystick / filtragem ====
#define JOY_CENTER       2048          // centro teórico do ADC 12 bits
#define JOY_DEADZONE     60            // ± zona morta (ajuste se precisar)
#define EMA_ALPHA        0.15f         // suavização (0..1); maior = menos suave

static inline void servo_pwm_init(void) {
    gpio_set_function(SERVO_PIN, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(SERVO_PIN);

    pwm_config cfg = pwm_get_default_config();
    // 125 MHz / 125 ≈ 1 MHz -> 1 tick = 1 µs
    pwm_config_set_clkdiv(&cfg, 125.0f);
    pwm_config_set_wrap(&cfg, PWM_WRAP_US);
    pwm_init(slice, &cfg, true);

    uint chan = pwm_gpio_to_channel(SERVO_PIN);
    // posição inicial no meio (~90°)
    pwm_set_chan_level(slice, chan, (uint16_t)((SERVO_MIN_US + SERVO_MAX_US) * 0.5f));
}

static inline void servo_write_us(float us) {
    if (us < SERVO_MIN_US) us = SERVO_MIN_US;
    if (us > SERVO_MAX_US) us = SERVO_MAX_US;
    uint slice = pwm_gpio_to_slice_num(SERVO_PIN);
    uint chan  = pwm_gpio_to_channel(SERVO_PIN);
    pwm_set_chan_level(slice, chan, (uint16_t)(us));
}

static inline void servo_write_angle(float deg) {
    if (deg < 0.0f)   deg = 0.0f;
    if (deg > 180.0f) deg = 180.0f;
    float us = SERVO_MIN_US + (deg / 180.0f) * (SERVO_MAX_US - SERVO_MIN_US);
    servo_write_us(us);
}

static inline void joystick_init(void) {
    adc_init();
    adc_gpio_init(JOY_VRX_GPIO); // VRx -> GP26 -> ADC0
    adc_gpio_init(JOY_VRY_GPIO); // VRy -> GP27 -> ADC1 (não usado, mas pronto)
}

// Lê um canal ADC (0..3) e retorna 0..4095
static inline uint16_t adc_read12(uint ch) {
    adc_select_input(ch);
    return adc_read();
}

int main() {
    stdio_init_all();

    servo_pwm_init();
    joystick_init();

    // Estado inicial
    float angle_deg = 90.0f;
    servo_write_angle(angle_deg);

    // Para EMA: guardar último valor "suavizado"
    float filtered_adc = (float)JOY_CENTER;

    while (true) {
        // 1) Leitura do joystick (eixo X)
        uint16_t raw = adc_read12(JOY_VRX_ADC_CH);

        // 2) Suavização (EMA)
        filtered_adc = (EMA_ALPHA * (float)raw) + ((1.0f - EMA_ALPHA) * filtered_adc);

        // 3) Aplicar zona morta próximo do centro
        float val = filtered_adc;
        if (val > (JOY_CENTER - JOY_DEADZONE) && val < (JOY_CENTER + JOY_DEADZONE)) {
            val = (float)JOY_CENTER;
        }

        // 4) Mapear 0..4095 -> 0..180°
        //    Observação: invert_angle = true se quiser que a esquerda seja 180° e direita 0°
        bool invert_angle = false;
        float norm = val / 4095.0f;          // 0..1
        float deg  = invert_angle ? (180.0f * (1.0f - norm)) : (180.0f * norm);

        // 5) Escrever no servo
        servo_write_angle(deg);

        // 6) Ritmo de atualização
        sleep_ms(10);
    }
}
