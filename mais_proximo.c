#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/adc.h"
#include "hardware/i2c.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"

// Inclua suas bibliotecas locais (certifique-se que os arquivos .h e .c estão no projeto)
#include "bh1750.h"
#include "ssd1306.h"

// ================= CONFIGURAÇÕES WI-FI =================
#define WIFI_SSID "Vinicius"
#define WIFI_PASSWORD "92259281"

// ================= PINOS E HARDWARE =================
#define SERVO_X_PIN        2
#define JOY_VRX_ADC_CH     0
#define BUTTON_START       5     // Botão físico
#define LED_GREEN_PIN      11    // LED Verde controlado via Web

#define I2C_BH1750         i2c0
#define SDA_BH1750         0
#define SCL_BH1750         1

#define I2C_OLED           i2c1
#define SDA_OLED           14
#define SCL_OLED           15

// ================= CONSTANTES =================
#define SERVO_MIN_US       600.0f
#define SERVO_MAX_US       2600.0f
#define PWM_WRAP_US        20000
#define JOY_CENTER_X       1859
#define EMA_ALPHA          0.15f

// ================= VARIÁVEIS GLOBAIS =================
typedef enum { MANUAL, SCANNING, RETURNING } SystemState;
SystemState current_state = MANUAL;

float max_lux = 0.0f;
float best_angle = 90.0f;
bool web_scan_request = false; // Flag para indicar pedido via Web

// ================= FUNÇÕES DO SERVO E DISPLAY =================

static inline void servo_pwm_init(uint gpio) {
    gpio_set_function(gpio, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(gpio);
    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_clkdiv(&cfg, 125.0f);
    pwm_config_set_wrap(&cfg, PWM_WRAP_US);
    pwm_init(slice, &cfg, true);
}

static inline void servo_write_angle(uint gpio, float deg) {
    if (deg < 0.0f) deg = 0.0f;
    if (deg > 180.0f) deg = 180.0f;
    float us = SERVO_MIN_US + (deg / 180.0f) * (SERVO_MAX_US - SERVO_MIN_US);
    pwm_set_chan_level(pwm_gpio_to_slice_num(gpio), pwm_gpio_to_channel(gpio), (uint16_t)us);
}

void update_display(float current_lux, float angle, char* status) {
    ssd1306_clear();
    char buf[32];
    ssd1306_draw_string(0, 0, status);
    snprintf(buf, sizeof(buf), "Lux: %.1f", current_lux);
    ssd1306_draw_string(0, 20, buf);
    snprintf(buf, sizeof(buf), "Ang: %.1f", angle);
    ssd1306_draw_string(0, 35, buf);
    snprintf(buf, sizeof(buf), "Max: %.1f", max_lux);
    ssd1306_draw_string(0, 50, buf);
    ssd1306_show();
}

// ================= SERVIDOR WEB (Lógica TCP) =================

static err_t tcp_server_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
    if (!p) {
        tcp_close(tpcb);
        return ERR_OK;
    }

    char *request = (char *)malloc(p->len + 1);
    memcpy(request, p->payload, p->len);
    request[p->len] = '\0';

    // printf("Request: %s\n", request); // Debug

    // Processamento das rotas
    if (strstr(request, "GET /scan") != NULL) {
        web_scan_request = true; // Ativa a flag para o main loop pegar
    }
    else if (strstr(request, "GET /green_on") != NULL) {
        gpio_put(LED_GREEN_PIN, 1);
    }
    else if (strstr(request, "GET /green_off") != NULL) {
        gpio_put(LED_GREEN_PIN, 0);
    }

    // Resposta HTML
    char html[2048];
    int len = snprintf(html, sizeof(html),
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n"
        "<!DOCTYPE html><html><head>"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<style>"
        "body { font-family: Arial; text-align: center; margin-top: 50px; background-color: #f0f0f0; }"
        "button { font-size: 20px; margin: 10px; padding: 15px 30px; border-radius: 8px; border: none; cursor: pointer; }"
        ".btn-scan { background-color: #2196F3; color: white; }"
        ".btn-on { background-color: #4CAF50; color: white; }"
        ".btn-off { background-color: #f44336; color: white; }"
        "</style></head><body>"
        "<h1>Controle do Sensor</h1>"
        "<p>Estado Atual: %s</p>"
        "<form action=\"/scan\"><button class=\"btn-scan\">INICIAR VARREDURA</button></form>"
        "<hr>"
        "<h2>Controle LED Verde</h2>"
        "<form action=\"/green_on\"><button class=\"btn-on\">Ligar LED</button></form>"
        "<form action=\"/green_off\"><button class=\"btn-off\">Desligar LED</button></form>"
        "</body></html>",
        (current_state == MANUAL) ? "Manual" : "Escaneando/Retornando"
    );

    tcp_write(tpcb, html, len, TCP_WRITE_FLAG_COPY);
    pbuf_free(p);
    free(request);
    return ERR_OK;
}

static err_t tcp_server_accept(void *arg, struct tcp_pcb *newpcb, err_t err) {
    tcp_recv(newpcb, tcp_server_recv);
    return ERR_OK;
}

void init_wifi_server() {
    if (cyw43_arch_init()) {
        printf("Falha ao iniciar Wi-Fi\n");
        return;
    }
    cyw43_arch_enable_sta_mode();
    printf("Conectando ao Wi-Fi...\n");
    
    if (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK, 30000)) {
        printf("Falha na conexao.\n");
        return;
    }
    printf("Conectado! IP: %s\n", ipaddr_ntoa(&netif_default->ip_addr));
    
    // Mostra IP no Display OLED rapidamente se possível, ou apenas no Serial
    
    struct tcp_pcb *server = tcp_new();
    tcp_bind(server, IP_ADDR_ANY, 80);
    server = tcp_listen(server);
    tcp_accept(server, tcp_server_accept);
    printf("Servidor HTTP rodando na porta 80.\n");
}

// ================= MAIN =================

int main() {
    stdio_init_all();
    
    // --- Inicialização Hardware ---
    servo_pwm_init(SERVO_X_PIN);
    
    // LED Verde
    gpio_init(LED_GREEN_PIN);
    gpio_set_dir(LED_GREEN_PIN, GPIO_OUT);
    gpio_put(LED_GREEN_PIN, 0);

    // Botão Físico
    gpio_init(BUTTON_START);
    gpio_set_dir(BUTTON_START, GPIO_IN);
    gpio_pull_up(BUTTON_START);

    // ADC
    adc_init();
    adc_gpio_init(26); // Pino do Joystick VRX (GP26 / ADC0)

    // I2C Sensor
    i2c_init(I2C_BH1750, 100 * 1000);
    gpio_set_function(SDA_BH1750, GPIO_FUNC_I2C);
    gpio_set_function(SCL_BH1750, GPIO_FUNC_I2C);
    gpio_pull_up(SDA_BH1750);
    gpio_pull_up(SCL_BH1750);
    bh1750_init(I2C_BH1750);

    // I2C Display
    i2c_init(I2C_OLED, 400 * 1000);
    gpio_set_function(SDA_OLED, GPIO_FUNC_I2C);
    gpio_set_function(SCL_OLED, GPIO_FUNC_I2C);
    gpio_pull_up(SDA_OLED);
    gpio_pull_up(SCL_OLED);
    ssd1306_init(I2C_OLED);

    // --- Inicialização Wi-Fi ---
    // Nota: cyw43_arch_init internamente inicializa coisas que podem conflitar se não cuidar da ordem,
    // mas aqui deve estar seguro.
    init_wifi_server();

    float filtered_x = JOY_CENTER_X;
    float current_angle = 90.0f;

    while (true) {
        // Mantém o Wi-Fi vivo
        cyw43_arch_poll();

        // Verifica gatilho de mudança de estado (Botão Físico OU Web Request)
        bool button_pressed = !gpio_get(BUTTON_START);
        
        if (button_pressed || web_scan_request) {
            if (button_pressed) sleep_ms(200); // Debounce só para o físico
            
            // Reseta a flag web
            web_scan_request = false; 

            if (current_state == MANUAL) {
                current_state = SCANNING;
                max_lux = 0;
                best_angle = 0;
            } else {
                current_state = MANUAL; // Permite cancelar/resetar
            }
        }

        // --- LÓGICA DE ESTADOS ---

        if (current_state == MANUAL) {
            // Leitura Joystick
            adc_select_input(JOY_VRX_ADC_CH);
            uint16_t raw_x = adc_read();
            filtered_x = EMA_ALPHA * raw_x + (1.0f - EMA_ALPHA) * filtered_x;
            current_angle = 180.0f * (filtered_x / 4095.0f);
            
            servo_write_angle(SERVO_X_PIN, current_angle);
            
            float lux = bh1750_read_lux(I2C_BH1750);
            update_display(lux, current_angle, "MODO: MANUAL");
            
            sleep_ms(20); 
        } 
        else if (current_state == SCANNING) {
            // Loop de varredura
            for (int a = 0; a <= 180; a += 2) {
                
                // IMPORTANTE: Poll do Wi-Fi dentro do loop de scan para não cair a conexão
                cyw43_arch_poll();
                
                servo_write_angle(SERVO_X_PIN, (float)a);
                sleep_ms(50); 
                
                float lux = bh1750_read_lux(I2C_BH1750);
                if (lux > max_lux) {
                    max_lux = lux;
                    best_angle = (float)a;
                }
                update_display(lux, (float)a, "ESCANEANDO...");
                
                // Permite cancelar pelo botão físico durante o scan
                if (!gpio_get(BUTTON_START)) {
                    current_state = MANUAL;
                    break;
                }
            }
            // Se terminou o loop sem cancelar
            if (current_state == SCANNING) {
                current_state = RETURNING;
            }
        } 
        else if (current_state == RETURNING) {
            cyw43_arch_poll();
            servo_write_angle(SERVO_X_PIN, best_angle);
            float lux = bh1750_read_lux(I2C_BH1750);
            update_display(lux, best_angle, "ALVO ENCONTRADO");
            
            // Pausa para visualização, mas mantendo Wi-Fi ativo
            for(int i=0; i<20; i++) {
                cyw43_arch_poll();
                sleep_ms(100);
            }
            // Retorna ao manual ou fica parado? O original não mudava state explicitamente
            // Aqui vou manter parado até novo comando, mas atualizando manual faria sentido
        }
    }
    
    cyw43_arch_deinit();
    return 0;
}