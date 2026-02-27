#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/api.h"       // Biblioteca Netconn (mais fácil para RTOS)
#include "lwip/dns.h"
#include "lwip/netdb.h"
#include "lwip/tcpip.h"
#include "lwip/altcp.h"
#include "lwip/altcp_tcp.h"

#include "FreeRTOS.h"
#include "task.h"
#include "DS18B20.h"

#include "hardware/sync.h"
#include "hardware/i2c.h"
#include "drivers/display/ssd1306.h"
#include "drivers/display/ssd1306_fonts.h"

#include "hardware/i2c.h"       // Biblioteca para comunicação I2C
#include <math.h>               // Biblioteca matemática (usada para sqrtf)


#define WIFI_SSID "Cisne"
#define WIFI_PASSWORD "1234567890"

#define THINGSPEAK_API_KEY "PUL37CK12UOSX36Q"
#define THINGSPEAK_SERVER "api.thingspeak.com"

#define LED_EXTERNO_PIN 11

// Pinos
#define DS_PIN 8
DS18B20 ds(pio0, DS_PIN);

// === Configurações iniciais ===
const int LED_G = 11;           // Define o pino GPIO 11 como o LED verde
bool led_on = false;           // Armazena o estado atual do LED (ligado ou desligado)

// === Definições do sensor GY-33 (TCS34725) ===
#define I2C_PORT i2c0           // Usa a interface I2C0
#define I2C_SDA 0               // SDA no pino GPIO 0
#define I2C_SCL 1               // SCL no pino GPIO 1
#define GY33_ADDR 0x29          // Endereço I2C padrão do sensor GY-33

// Registradores internos do sensor
#define ENABLE_REG 0x00         // Habilita o sensor (bit PON e AEN)
#define ID_REG 0x12             // Registrador de identificação (deve retornar 0x44)
#define CDATA_LOW 0x14          // Registrador do canal "Clear" (luminosidade geral)


// Variável global da temperatura
volatile float temperature = 0.0f;
volatile bool wifi_conectado = false;

// === Funções extras ===

// === Funções para comunicação com o sensor ===

// Escreve um valor em um registrador do sensor
void write_register(uint8_t reg, uint8_t value) {
    uint8_t buf[] = { static_cast<uint8_t>(0x80 | reg), value }; // 0x80 ativa o bit de comando para o registrador
    i2c_write_blocking(I2C_PORT, GY33_ADDR, buf, 2, false); // Envia os dois bytes via I2C
}

// Lê 1 byte de um registrador do sensor
uint8_t read_register(uint8_t reg) {
    uint8_t val;
    uint8_t cmd = 0x80 | reg;
    i2c_write_blocking(I2C_PORT, GY33_ADDR, &cmd, 1, true);   // Envia o registrador a ser lido
    i2c_read_blocking(I2C_PORT, GY33_ADDR, &val, 1, false);   // Lê o valor do registrador
    return val;
}

// Lê 2 bytes (palavra de 16 bits) a partir de um registrador
uint16_t read_word(uint8_t reg) {
    uint8_t cmd = 0x80 | reg;
    uint8_t data[2];
    i2c_write_blocking(I2C_PORT, GY33_ADDR, &cmd, 1, true);   // Envia comando de leitura
    i2c_read_blocking(I2C_PORT, GY33_ADDR, data, 2, false);   // Lê os dois bytes
    return (data[1] << 8) | data[0];                          // Junta os dois bytes em uma palavra
}

// === Função de configuração inicial ===
void setup() {
    // stdio_init_all();                         // Inicializa USB, UART e outras interfaces padrão
    gpio_init(LED_G);                         // Inicializa o pino do LED
    gpio_set_dir(LED_G, GPIO_OUT);            // Define o pino como saída

    // Inicializa a interface I2C com velocidade de 100kHz
    i2c_init(I2C_PORT, 100 * 1000);
    gpio_set_function(I2C_SDA, GPIO_FUNC_I2C); // Define GPIOs como funções I2C
    gpio_set_function(I2C_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA);                    // (obrigatório em I2C)
    gpio_pull_up(I2C_SCL);

    // Verifica se o sensor está respondendo corretamente
    bool sensor_ok = false;
    uint8_t id = 0;

    for (int i = 0; i < 3; i++) {             // Tenta ler o ID 3 vezes
        id = read_register(ID_REG);
        if (id == 0x44) {                     // ID correto do sensor GY-33 (TCS34725)
            sensor_ok = true;
            break;
        }
        sleep_ms(10);                         // Espera um pouco entre tentativas
    }

    printf("Sensor ID lido: 0x%02X\n", id);   // Exibe o ID lido

    if (!sensor_ok) {
        printf("Sensor GY-33 não detectado — prosseguindo sem ele.\n");
    }

    // Ativa o sensor: PON (bit 0) + AEN (bit 1) = 0x03
    write_register(ENABLE_REG, 0x03);
}

// === Estrutura para armazenar cores de referência ===
typedef struct {
    const char* nome;     // Nome da cor
    float r, g, b;        // Componentes normalizadas RGB
} CorRef;

// === Função que detecta a cor mais próxima com base em RGB normalizado ===
const char* detectar_cor(uint16_t r, uint16_t g, uint16_t b, uint16_t c) {
    if (c < 100) return "Preto"; // Se a iluminação for muito baixa, assume preto

    // Normaliza os valores RGB para a escala 0–255
    float rn = (r * 255.0f) / c;
    float gn = (g * 255.0f) / c;
    float bn = (b * 255.0f) / c;

    // Garante que o valor máximo não ultrapasse 255
    if (rn > 255) rn = 255;
    if (gn > 255) gn = 255;
    if (bn > 255) bn = 255;

    // Lista de cores de referência (baseada em medições reais)
    CorRef cores[] = {
        { "Preto",   (166*255.0f)/726,   (256*255.0f)/726,   (242*255.0f)/726 },
        { "Branco",  (2072*255.0f)/7867, (2765*255.0f)/7867, (2540*255.0f)/7867 },
        { "Amarelo", (1505*255.0f)/4163, (1554*255.0f)/4163, (813*255.0f)/4163 },
        { "Laranja", (1019*255.0f)/2327, (740*255.0f)/2327,  (398*255.0f)/2327 },
        { "Azul",    (295*255.0f)/2341,  (663*255.0f)/2341,  (1262*255.0f)/2341 }
    };

    float menor_dist = 1e6; // Inicia com uma distância grande
    const char* cor_resultado = "Desconhecida";

    // Compara a cor lida com cada cor de referência usando distância euclidiana
    for (int i = 0; i < sizeof(cores)/sizeof(cores[0]); i++) {
        float dr = rn - cores[i].r;
        float dg = gn - cores[i].g;
        float db = bn - cores[i].b;
        float dist = sqrtf(dr*dr + dg*dg + db*db); // Distância entre cores

        if (dist < menor_dist) {
            menor_dist = dist;
            cor_resultado = cores[i].nome;
        }
    }

    return cor_resultado;
}

// === Fim Funções extras ===


// ====== FreeRTOS (alocação estática obrigatória) ======
extern "C" {
    void vApplicationGetIdleTaskMemory(StaticTask_t **ppxIdleTaskTCBBuffer, StackType_t **ppxIdleTaskStackBuffer, uint32_t *pulIdleTaskStackSize) {
            static StaticTask_t xIdleTaskTCB;
            static StackType_t uxIdleTaskStack[configMINIMAL_STACK_SIZE];

            *ppxIdleTaskTCBBuffer  = &xIdleTaskTCB;
            *ppxIdleTaskStackBuffer = uxIdleTaskStack;
            *pulIdleTaskStackSize = configMINIMAL_STACK_SIZE;
        }


    void vApplicationGetTimerTaskMemory( StaticTask_t **ppxTimerTaskTCBBuffer, StackType_t **ppxTimerTaskStackBuffer, uint32_t *pulTimerTaskStackSize) {
        static StaticTask_t xTimerTaskTCB;
        static StackType_t uxTimerTaskStack[configTIMER_TASK_STACK_DEPTH];

        *ppxTimerTaskTCBBuffer  = &xTimerTaskTCB;
        *ppxTimerTaskStackBuffer = uxTimerTaskStack;
        *pulTimerTaskStackSize = configTIMER_TASK_STACK_DEPTH;
    }
}
// =====================================================

// ===================== TASK 1 =====================
void led_interno_task(void *pvParameters) 
{
    if (cyw43_arch_init()) {
        printf("Falha ao inicializar Wi-Fi\n");
        vTaskDelete(NULL);
    }

    cyw43_arch_enable_sta_mode();
    printf("Conectando ao Wi-Fi...\n");

    if (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_AES_PSK, 30000) != 0) {
        printf("Falha ao conectar no Wi-Fi\n");
    } else {
        printf("Wi-Fi conectado com sucesso!\n");
        wifi_conectado = true; // <--- LIBERA O ENVIO PARA O THINGSPEAK
    }

    while (true) {
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(100)); // Pisca curto para indicar atividade
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
        vTaskDelay(pdMS_TO_TICKS(900));
    }
}

// ===================== TASK 2 =====================
void led_externo_task(void *pvParameters) 
{
    gpio_init(LED_EXTERNO_PIN);
    gpio_set_dir(LED_EXTERNO_PIN, GPIO_OUT);

    while (true) {
        gpio_put(LED_EXTERNO_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(200));
        gpio_put(LED_EXTERNO_PIN, 0);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}


// ===================== TASK 3 =====================
void temperatura_task(void *pvParameters) {
    while(1){
        ds.convert();
        vTaskDelay(pdMS_TO_TICKS(800)); // Espera o sensor processar
        temperature = ds.getTemperature();
        printf("Temperatura: %.2f C\n", temperature);
        vTaskDelay(pdMS_TO_TICKS(4200)); 
    }
}


// ===================== TASK 4: THINGSPEAK (ENVIO) =====================
void thingspeak_task(void *pvParameters) {
    struct netbuf *inbuf;
    char *buf;
    u16_t buflen;

    while (true) {
        // 1. Verifica se o Wi-Fi está conectado a cada ciclo
        if (!wifi_conectado) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue; // Pula o resto e tenta de novo em 1s
        }

        struct netconn *conn;
        ip_addr_t remote_addr;
        err_t err;

        printf("Resolvendo DNS do ThingSpeak...\n");
        err = netconn_gethostbyname(THINGSPEAK_SERVER, &remote_addr);
        
        if (err == ERR_OK) {
            conn = netconn_new(NETCONN_TCP);
            
            // 2. Verifica se houve memória para criar a conexão
            if (conn != NULL) { 
                // Define um timeout de 5 segundos para não travar a task caso a rede fique lenta
                vTaskDelay(pdMS_TO_TICKS(5000)); 

                err = netconn_connect(conn, &remote_addr, 80);

                if (err == ERR_OK) {
                    char buffer[256];
                    snprintf(buffer, sizeof(buffer),
                        "GET /update?api_key=%s&field1=%.2f HTTP/1.1\r\n"
                        "Host: %s\r\n"
                        "Connection: close\r\n\r\n",
                        THINGSPEAK_API_KEY, temperature, THINGSPEAK_SERVER);

                    err = netconn_write(conn, buffer, strlen(buffer), NETCONN_COPY);
                    
                    if(err == ERR_OK) {
                        printf("Requisição enviada. Aguardando resposta...\n");
                        
                        // 3. LEITURA DA RESPOSTA (Obrigatório para limpar os buffers do lwIP)
                        // Vai ler até o ThingSpeak fechar a conexão (ERR_CLSD) ou dar Timeout
                        while (netconn_recv(conn, &inbuf) == ERR_OK) {
                            netbuf_data(inbuf, (void**)&buf, &buflen);
                            printf("%.*s", buflen, buf); // ver a resposta do servidor no terminal, descomente a linha abaixo:
                            netbuf_delete(inbuf); // Libera o bloco de memória lido
                        }
                        printf("Sucesso! Ciclo finalizado.\n");
                    } else {
                        printf("Erro ao escrever dados HTTP (err: %d)\n", err);
                    }
                } else {
                    printf("Falha na conexão TCP com ThingSpeak (err: %d)\n", err);
                }
                
                // Fecha e deleta o socket de forma segura
                netconn_close(conn);
                netconn_delete(conn);
            } else {
                printf("Falha ao alocar memória para netconn_new().\n");
            }
        } else {
            printf("Falha no DNS (err: %d)\n", err);
        }

        // Aguarda 20 segundos antes da próxima leitura
        vTaskDelay(pdMS_TO_TICKS(20000)); 
    }
}


// ===================== TASK 5 =====================
void oled_task(void *pvParameters) {
    // Driver já configura I2C (pinos 14/15) internamente
    ssd1306_Init();

    // Tela de apresentação
    ssd1306_Fill(Black);
    ssd1306_SetCursor(0, 20);
    ssd1306_WriteString((char*)"Raspberry", Font_11x18, White);
    ssd1306_SetCursor(0, 40);
    ssd1306_WriteString((char*)"Pico W", Font_11x18, White);
    ssd1306_UpdateScreen();
    vTaskDelay(pdMS_TO_TICKS(3000));

    // Tela de verificação de status das tasks
    ssd1306_Fill(Black);
    ssd1306_SetCursor(0, 06);
    ssd1306_WriteString((char*)"FreeRTOS", Font_7x10, White);
    ssd1306_SetCursor(0, 16);
    ssd1306_WriteString((char*)"OLED Task OK", Font_7x10, White);
    ssd1306_SetCursor(0, 26);
    ssd1306_WriteString((char*)"LED's Task OK", Font_7x10, White);
    ssd1306_SetCursor(0, 36);
    ssd1306_WriteString((char*)"Temperat. Task OK", Font_7x10, White);
    ssd1306_SetCursor(0, 46);
    ssd1306_WriteString((char*)"ThingSpeak Task OK", Font_7x10, White);
    ssd1306_UpdateScreen();
    vTaskDelay(pdMS_TO_TICKS(4000));

    while (true) {
        // Sensor de temperatura
        ssd1306_Fill(Black);
        ssd1306_SetCursor(0, 20);
        ssd1306_WriteString((char*)"Temperatura", Font_11x18, White);
        char tempStr[20];
        snprintf(tempStr, sizeof(tempStr), "%.2f oC", temperature);

        ssd1306_SetCursor(0, 40);
        ssd1306_WriteString(tempStr, Font_11x18, White);
        ssd1306_UpdateScreen();

        vTaskDelay(pdMS_TO_TICKS(2000));

        // Sensor de cor para pH
        ssd1306_Fill(Black);
        ssd1306_SetCursor(0, 20);
        ssd1306_WriteString((char*)"Result Cor:", Font_11x18, White);
        ssd1306_SetCursor(0, 40);
        ssd1306_WriteString((char*)"Vermelho", Font_11x18, White);
        ssd1306_UpdateScreen();

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}


// ===================== TASK 6 =====================
void ph_task(void *pvParameters) {
    // Variáveis para armazenar os valores de cor do sensor
    uint16_t red = 0, green = 0, blue = 0, clear = 0;

    // Controle de tempo para eventos periódicos
    uint32_t last_print_time = 0;
    uint32_t last_toggle_time = 0;
    uint32_t last_sensor_read = 0;

    uint32_t now = to_ms_since_boot(get_absolute_time()); // Tempo atual em ms

        // Pisca o LED verde a cada 500 ms
        if (now - last_toggle_time >= 500) {
            gpio_put(LED_G, led_on);        // Atualiza o LED
            led_on = !led_on;               // Alterna o estado do LED
            last_toggle_time = now;
        }

        // Lê o sensor a cada 1000 ms
        if (now - last_sensor_read >= 1000) {
            clear = read_word(CDATA_LOW);         // Lê canal clear
            red   = read_word(CDATA_LOW + 2);     // Lê canal vermelho
            green = read_word(CDATA_LOW + 4);     // Lê canal verde
            blue  = read_word(CDATA_LOW + 6);     // Lê canal azul
            last_sensor_read = now;

            // Identifica a cor
            const char *cor_detectada = detectar_cor(red, green, blue, clear);

            // Imprime os valores lidos e a cor detectada
            printf("Sensor R: %u\tG: %u\tB: %u\tC: %u\t-> %s\n", red, green, blue, clear, cor_detectada);

            last_print_time = now;
        }

        // Mantém o sistema rodando suavemente (boa prática com watchdog)
        tight_loop_contents();
}


int main() {
    // Variáveis para armazenar os valores de cor do sensor
    uint16_t red = 0, green = 0, blue = 0, clear = 0;

    // Controle de tempo para eventos periódicos
    uint32_t last_print_time = 0;
    uint32_t last_toggle_time = 0;
    uint32_t last_sensor_read = 0;
    
    stdio_init_all();
    sleep_ms(6000); // Aguarda USB serial

    setup(); // Inicializa o sistema (GPIO, I2C, sensor)
    printf("Sistema iniciado: GY-33\n");

    // Cria as tarefas
    xTaskCreate(led_interno_task, "WiFi_Task", 2048, NULL, 1, NULL);
    // xTaskCreate(led_externo_task, "LED_Ext_Task", 256, NULL, 1, NULL);
    xTaskCreate(temperatura_task, "Temp_Task", 1024, NULL, 1, NULL);
    xTaskCreate(thingspeak_task, "TS_Task", 2048, NULL, 1, NULL);
    xTaskCreate(oled_task, "OLED_Task", 1024, NULL, 1, NULL);
    // xTaskCreate(ph_task, "PH_task", 1024, NULL, 1, NULL);

    // Inicia o FreeRTOS
    vTaskStartScheduler();

    while(1){
        uint32_t now = to_ms_since_boot(get_absolute_time()); // Tempo atual em ms

        // Pisca o LED verde a cada 500 ms
        if (now - last_toggle_time >= 500) {
            gpio_put(LED_G, led_on);        // Atualiza o LED
            led_on = !led_on;               // Alterna o estado do LED
            last_toggle_time = now;
        }

        // Lê o sensor a cada 1000 ms
        if (now - last_sensor_read >= 1000) {
            clear = read_word(CDATA_LOW);         // Lê canal clear
            red   = read_word(CDATA_LOW + 2);     // Lê canal vermelho
            green = read_word(CDATA_LOW + 4);     // Lê canal verde
            blue  = read_word(CDATA_LOW + 6);     // Lê canal azul
            last_sensor_read = now;

            // Identifica a cor
            const char *cor_detectada = detectar_cor(red, green, blue, clear);

            // Imprime os valores lidos e a cor detectada
            printf("Sensor R: %u\tG: %u\tB: %u\tC: %u\t-> %s\n", red, green, blue, clear, cor_detectada);

            last_print_time = now;
        }

        // Mantém o sistema rodando suavemente (boa prática com watchdog)
        tight_loop_contents();

    }; // Nunca chega aqui
}

// Função chamada se houver estouro de pilha (Stack Overflow)
extern "C" void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName) {
    printf("ERRO: Stack Overflow na tarefa: %s\n", pcTaskName);
    while(1); // Trava aqui para você ver o erro no terminal
}

// Função chamada se faltar memória RAM (Heap)
extern "C" void vApplicationMallocFailedHook(void) {
    printf("ERRO: Falha de alocação de memória (Malloc Failed)\n");
    while(1);
}
