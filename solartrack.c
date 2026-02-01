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

// --- Bibliotecas FreeRTOS ---
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

// --- Suas bibliotecas locais ---
#include "bh1750.h"
#include "ssd1306.h"

// ================= CONFIGURAÇÕES WI-FI =================
#define WIFI_SSID "Vinicius"
#define WIFI_PASSWORD "92259281"

// ================= PINOS E HARDWARE =================
#define SERVO_X_PIN        2
#define JOY_VRX_ADC_CH     0
#define BUTTON_START       5    
#define LED_GREEN_PIN      11   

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

// Tipos de Comandos para a Fila
typedef enum {
    CMD_TOGGLE_MODE, // Alternar entre Manual/Scan
    CMD_LED_ON,
    CMD_LED_OFF
} CommandType;

// Estados do Sistema
typedef enum { MANUAL, SCANNING, RETURNING } SystemState;

// Variáveis Globais (Protegidas ou Apenas Leitura)
SystemState current_state = MANUAL;
QueueHandle_t commandQueue; // Fila para receber comandos do Wi-Fi ou Botão

// ================= FUNÇÕES AUXILIARES DE HARDWARE =================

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

void update_display(float current_lux, float angle, float max_lux, char* status) {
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

// ================= LÓGICA DO SERVIDOR WEB =================

static err_t tcp_server_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
    if (!p) {
        tcp_close(tpcb);
        return ERR_OK;
    }

    char *request = (char *)malloc(p->len + 1);
    memcpy(request, p->payload, p->len);
    request[p->len] = '\0';

    CommandType cmd;

    // Processamento das rotas - Envia para a Fila ao invés de setar flag global
    if (strstr(request, "GET /scan") != NULL) {
        cmd = CMD_TOGGLE_MODE;
        xQueueSend(commandQueue, &cmd, 0);
    }
    else if (strstr(request, "GET /green_on") != NULL) {
        cmd = CMD_LED_ON;
        xQueueSend(commandQueue, &cmd, 0);
    }
    else if (strstr(request, "GET /green_off") != NULL) {
        cmd = CMD_LED_OFF;
        xQueueSend(commandQueue, &cmd, 0);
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
        "<h1>Controle RTOS</h1>"
        "<p>Estado Atual: %s</p>"
        "<form action=\"/scan\"><button class=\"btn-scan\">ALTERAR MODO (MANUAL/SCAN)</button></form>"
        "<hr>"
        "<h2>LED Verde</h2>"
        "<form action=\"/green_on\"><button class=\"btn-on\">Ligar</button></form>"
        "<form action=\"/green_off\"><button class=\"btn-off\">Desligar</button></form>"
        "</body></html>",
        (current_state == MANUAL) ? "Manual" : "Escaneando"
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

// ================= TAREFAS FREERTOS =================

// Tarefa 1: Gerencia o Wi-Fi e Servidor Web
void wifi_task(void *pvParameters) {
    if (cyw43_arch_init()) {
        printf("Falha ao iniciar Wi-Fi\n");
        vTaskDelete(NULL);
    }
    cyw43_arch_enable_sta_mode();
    printf("Conectando ao Wi-Fi...\n");

    // Tenta conectar (bloqueante, mas ok pois estamos numa tarefa dedicada)
    if (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK, 30000)) {
        printf("Falha na conexao Wi-Fi.\n");
    } else {
        printf("Conectado! IP: %s\n", ipaddr_ntoa(&netif_default->ip_addr));
        
        struct tcp_pcb *server = tcp_new();
        tcp_bind(server, IP_ADDR_ANY, 80);
        server = tcp_listen(server);
        tcp_accept(server, tcp_server_accept);
    }

    while (true) {
        // Fundamental para manter o Wi-Fi vivo no modo polling
        cyw43_arch_poll(); 
        vTaskDelay(pdMS_TO_TICKS(10)); // Libera CPU por 10ms
    }
}

// Tarefa 2: Leitura do Botão (Debounce)
void button_task(void *pvParameters) {
    int estadoBotaoAnterior = 1;

    while (true) {
        int estadoBotao = gpio_get(BUTTON_START);

        if (estadoBotao == 0 && estadoBotaoAnterior == 1) {
             CommandType cmd = CMD_TOGGLE_MODE;
             // Envia comando para a fila
             xQueueSend(commandQueue, &cmd, 0);
             printf("Botao pressionado. Comando enviado.\n");
        }
        estadoBotaoAnterior = estadoBotao;
        vTaskDelay(pdMS_TO_TICKS(100)); // Debounce simplificado
    }
}

// Tarefa 3: Lógica de Controle (Display, Servo, Sensores)
void control_task(void *pvParameters) {
    float filtered_x = JOY_CENTER_X;
    float current_angle = 90.0f;
    float max_lux = 0.0f;
    float best_angle = 0.0f;
    CommandType receivedCmd;

    while (true) {
        // 1. Verificar se há comandos na fila (não bloqueante)
        if (xQueueReceive(commandQueue, &receivedCmd, 0) == pdTRUE) {
            if (receivedCmd == CMD_TOGGLE_MODE) {
                if (current_state == MANUAL) {
                    current_state = SCANNING;
                    max_lux = 0; // Resetar max
                } else {
                    current_state = MANUAL; // Cancelar scan
                }
            }
            else if (receivedCmd == CMD_LED_ON) {
                gpio_put(LED_GREEN_PIN, 1);
            }
            else if (receivedCmd == CMD_LED_OFF) {
                gpio_put(LED_GREEN_PIN, 0);
            }
        }

        // 2. Máquina de Estados
        if (current_state == MANUAL) {
            // Leitura Joystick
            adc_select_input(JOY_VRX_ADC_CH);
            uint16_t raw_x = adc_read();
            filtered_x = EMA_ALPHA * raw_x + (1.0f - EMA_ALPHA) * filtered_x;
            current_angle = 180.0f * (filtered_x / 4095.0f);
            
            servo_write_angle(SERVO_X_PIN, current_angle);
            
            float lux = bh1750_read_lux(I2C_BH1750);
            update_display(lux, current_angle, max_lux, "MODO: MANUAL");
            
            vTaskDelay(pdMS_TO_TICKS(50));
        } 
        else if (current_state == SCANNING) {
            // Varredura
            for (int a = 0; a <= 180; a += 5) { // Passo de 5 para ser mais rapido no exemplo
                
                // Verificar interrupção (comando via fila) durante o loop
                if (xQueueReceive(commandQueue, &receivedCmd, 0) == pdTRUE) {
                     if (receivedCmd == CMD_TOGGLE_MODE) {
                         current_state = MANUAL;
                         break; // Sai do loop for
                     }
                }

                servo_write_angle(SERVO_X_PIN, (float)a);
                vTaskDelay(pdMS_TO_TICKS(50)); // Delay do FreeRTOS
                
                float lux = bh1750_read_lux(I2C_BH1750);
                if (lux > max_lux) {
                    max_lux = lux;
                    best_angle = (float)a;
                }
                update_display(lux, (float)a, max_lux, "ESCANEANDO...");
            }

            if (current_state == SCANNING) {
                current_state = RETURNING;
            }
        } 
        else if (current_state == RETURNING) {
            servo_write_angle(SERVO_X_PIN, best_angle);
            float lux = bh1750_read_lux(I2C_BH1750);
            update_display(lux, best_angle, max_lux, "ALVO ENCONTRADO");
            
            // Fica aqui por um tempo ou volta para manual?
            // Vou mandar voltar para manual automaticamente após 3 segundos
            vTaskDelay(pdMS_TO_TICKS(3000));
            current_state = MANUAL;
        }
    }
}

// ================= MAIN =================

int main() {
    stdio_init_all();

    // --- Inicialização Hardware (GPIOs, ADC, I2C) ---
    // Fazemos isso antes do scheduler para garantir estado inicial
    servo_pwm_init(SERVO_X_PIN);

    gpio_init(LED_GREEN_PIN);
    gpio_set_dir(LED_GREEN_PIN, GPIO_OUT);
    gpio_put(LED_GREEN_PIN, 0);

    gpio_init(BUTTON_START);
    gpio_set_dir(BUTTON_START, GPIO_IN);
    gpio_pull_up(BUTTON_START);

    adc_init();
    adc_gpio_init(26);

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

    // --- Criação das Estruturas do RTOS ---
    commandQueue = xQueueCreate(10, sizeof(CommandType));

    // --- Criação das Tarefas ---
    // Task WiFi: Prioridade normal, stack maior pois roda lwIP
    xTaskCreate(wifi_task, "WiFi Task", 4096, NULL, 1, NULL);
    
    // Task Controle: Prioridade normal, stack padrão
    xTaskCreate(control_task, "Control Logic", 2048, NULL, 1, NULL);

    // Task Botão: Prioridade levemente maior para responsividade
    xTaskCreate(button_task, "Button Task", 1024, NULL, 2, NULL);

    printf("Iniciando Scheduler FreeRTOS...\n");
    vTaskStartScheduler();

    while(1); // Nunca deve chegar aqui
    return 0;
}