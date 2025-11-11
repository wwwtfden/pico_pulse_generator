#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"


#define BUTTON_GPIO 24
#define DEFAULT_PULSE_GPIO 11
#define LED_GPIO 25
#define DEFAULT_PULSE_DURATION_MS 100
#define DEBOUNCE_MS 50 // защита от дребезга
#define INPUT_BUFFER_SIZE 64

#define DEFAULT_PWM_DURATION_US 150
#define DEFAULT_PWM_PERIOD_US 150

/* Globals */

static uint64_t last_interrupt_time = 0;
static bool pulse_in_progress = false;
static bool pwm_in_progress = false;
static uint32_t current_pulse_duration = DEFAULT_PULSE_DURATION_MS;
static uint32_t current_pulse_gpio = DEFAULT_PULSE_GPIO; // текущий GPIO для генерации
static uint32_t pwm_duration_us = DEFAULT_PWM_DURATION_US;
static uint32_t pwm_period_us = DEFAULT_PWM_PERIOD_US;
static char input_buffer[INPUT_BUFFER_SIZE]; // буфер строки
static size_t input_buffer_pos = 0; // буфер ввода позиции (глоб)

static uint pwm_slice = 0;
static uint pwm_channel = 0;

bool is_valid_gpio(uint32_t gpio) 
{
    if (gpio >= 0 && gpio <= 15) 
        return true;
    // if (gpio >= 0 && gpio <= 23) 
    // {
    //     return true;
    // }
    // // GPIO 26-29 - специальные (ADC)
    // if (gpio >= 26 && gpio <= 29) {
    //     return true;
    // }
    return false;
}

void deinit_pulse_gpio(uint32_t gpio) 
{
    gpio_put(gpio, 0);
    gpio_init(gpio);
    gpio_set_dir(gpio, GPIO_IN);
    printf("OK: GPIO%u deinit!\n", gpio);
}

void init_pulse_gpio(uint32_t gpio) 
{
    gpio_init(gpio);
    gpio_set_dir(gpio, GPIO_OUT);
    gpio_put(gpio, 0);
    
    printf("OK: GPIO%u init!\n", gpio);
}

bool is_gpio_reserved(uint32_t gpio) 
{
    return gpio == BUTTON_GPIO || gpio == LED_GPIO;
}

void print_help(void) 
{
    printf("\n");
    printf("========================================================\n");
    printf("           HELP - PULSE GENERATOR MANUAL              \n");
    printf("========================================================\n");
    printf("\n");
    printf("COMMANDS:\n");
    printf("  g or G       - Generate pulse with current duration\n");
    printf("  <number>g         - Set duration and generate pulse\n");
    printf("  <number>G         - Set duration and generate pulse\n");
    printf("  s or S                - Set GPIO port to generation\n");
    printf("  p or P       - Generate pulse with current duration\n");
    printf("  <number.number>p  - Set duration and generate pulse\n");
    printf("  <number.number>P  - Set duration and generate pulse\n");
    printf("\n");
    printf("EXAMPLES:\n");
    printf("  g    - Generate %u ms pulse\n", current_pulse_duration);
    printf("  50g                        - Set 50 ms and generate\n");
    printf("  200G                      - Set 200 ms and generate\n");
    printf("  1000g                    - Set 1000 ms and generate\n");
    printf("  14S             - Set GPIO 14 to impulse generation\n");
    printf("  11s             - Set GPIO 11 to impulse generation\n");
    printf("  150.150p       - Launch PWM gen t=150us, pause 150us\n");
    printf("  100.50P         - Launch PWM gen t=100us, pause 50us\n");
    printf("\n");
    printf("INFO:\n");
    printf("Current pulse duration: %u ms\n", current_pulse_duration);
    printf("Default duration: %u ms\n", DEFAULT_PULSE_DURATION_MS);
    printf("Current output GPIO: %u\n", current_pulse_gpio);
    printf("Default output GPIO: %u\n", DEFAULT_PULSE_GPIO);
    // printf("Reset on restart: YES (restored to default)\n");
    printf("Range for GPIO imp dur: 1 - 10000 ms\n");
    printf("\n");
    printf("Enter command (h - help): ");
    fflush(stdout);
}

void print_status(void)
{
    printf("\n");
    printf("--- Current Parameters ---\n");
    printf("Pulse duration: %u ms\n", current_pulse_duration);
    printf("Pulse GPIO: %d\n", current_pulse_gpio);
    printf("PWM duration: %u us\n", pwm_duration_us);
    printf("PWM period: %u us\n", pwm_period_us);
    printf("\n");
    printf("Enter command (h - help): ");
    fflush(stdout);
}

void send_pulse(void) 
{ 
    if (pulse_in_progress || pwm_in_progress) 
    {
        printf("Error: Generation in progress! Please wait...\n");
        return;
    }

    uint64_t start_time = time_us_64();
    uint64_t target_duration = current_pulse_duration * 1000;  /* мс -> мкс */

    gpio_put(LED_GPIO, 1);
    
    gpio_put(current_pulse_gpio, 1);

    while ((time_us_64() - start_time) < target_duration) 
    {
        __asm("nop");    /* Для увеличения точности */
    }
    
    gpio_put(current_pulse_gpio, 0);    // LOW - конец
    
    printf("> Generation complete!\n");
    printf("=========================================\n");
    gpio_put(LED_GPIO, 0);
}

void setup_hardware_pwm(uint gpio, uint32_t duration_us, uint32_t period_us)
{
    gpio_set_function(gpio, GPIO_FUNC_PWM);
    
    pwm_slice = pwm_gpio_to_slice_num(gpio);
    pwm_channel = pwm_gpio_to_channel(gpio);
    
    /* 
        Частота PWM = sys_clk / (clkdiv * (wrap + 1))
        sys_clk = 125 MHz на RP2040
        Нам нужен таймер 1 мкс, поэтому нужна частота 1 MHz
        125 MHz / 1 MHz = 125 (clkdiv) 
    */
    
    uint32_t total_period_us = duration_us + period_us;
    uint32_t wrap = total_period_us - 1;
    uint32_t level = duration_us;
    
    /* Установить clkdiv для получения 1 мкс тактирования */
    pwm_set_clkdiv(pwm_slice, 125.0f);
    
    /* Установить wrap */
    pwm_set_wrap(pwm_slice, wrap);
    
    /* Установить скважность (уровень для достижения HIGH времени) */
    pwm_set_chan_level(pwm_slice, pwm_channel, level);
    
    /* Включить PWM */
    pwm_set_enabled(pwm_slice, true);
}

void stop_hardware_pwm(uint gpio)
{
    /* Отключить PWM */
    pwm_set_enabled(pwm_slice, false);
    
    /* Вернуть GPIO в обычный режим */
    gpio_set_function(gpio, GPIO_FUNC_SIO);
    gpio_set_dir(gpio, GPIO_OUT);
    gpio_put(gpio, 0);
}


void send_pwm_burst(void) 
{
    if (pulse_in_progress || pwm_in_progress) 
    {
        printf("Error: Generation in progress! Please wait...\n");
        return;
    }
    
    pwm_in_progress = true;
    
    printf("\n━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
    printf("► Generating HARDWARE PWM on GPIO%u\n", current_pulse_gpio);
    printf(" ├─ Duration (HIGH): %u us\n", pwm_duration_us);
    printf(" └─ Period (LOW): %u us\n", pwm_period_us);
    printf(" └─ Freq: %u Hz\n", 1000000 / (pwm_duration_us + pwm_period_us));
    printf(" └─ Accuracy: Hardware (±8ns)\n");
    printf("> Press any key to stop\n");
    printf("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
    gpio_put(LED_GPIO, 1);
    
    setup_hardware_pwm(current_pulse_gpio, pwm_duration_us, pwm_period_us);

    while (1) 
    {
        int ch = getchar_timeout_us(100000);
        if (ch != PICO_ERROR_TIMEOUT && ch >= 0) 
        {
            break;
        }
    }
    
    stop_hardware_pwm(current_pulse_gpio);
    gpio_put(LED_GPIO, 0);

    printf("\n");
    printf("> PWM generation stopped!\n");
    printf("━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n\n");
}


bool is_valid_duration(uint32_t duration) 
{
    return duration >= 1 && duration <= 10000;
}

bool is_valid_pwm_param(uint32_t param) 
{
    return param >= 1 && param <= 1000000; /* От 1 мкс до 1 с*/
}

void process_input(const char *cmd) 
{
    if (cmd[0] == '\0') {
        return;
    }
    
    char first = tolower(cmd[0]);
    
    if (first == 'h' && strlen(cmd) == 1) 
    {
        print_help();
        return;
    }

    if ((first == 'i' && strlen(cmd) == 1) || strcmp(cmd, "info") == 0) 
    {
        print_status();
        return;
    }

    if (first == 'g' && strlen(cmd) == 1) 
    {
        send_pulse();
        return;
    }

    if (first == 'p' && strlen(cmd) == 1) 
    {
        printf("\nPWM params: длитель=%u мкс, период=%u мкс\n", 
               pwm_duration_us, pwm_period_us);
        send_pwm_burst();
        return;
    }

    size_t len = strlen(cmd);
    char last = tolower(cmd[len - 1]);
    
    if (last == 'g' && len > 1) 
    {
        /* Попытаться распарсить число */
        char *endptr;
        uint32_t new_duration = (uint32_t)strtoul(cmd, &endptr, 10);
        
        /* Проверить, что после числа идёт 'g' или 'G' */
        if (*endptr == 'g' || *endptr == 'G') 
        {
            if (is_valid_duration(new_duration)) 
            {
                current_pulse_duration = new_duration;
                printf("\nOK: Duration set: %u ms\n", current_pulse_duration);
                send_pulse();
            } else {
                printf("\nError: number must be within 1-10000 мс\n");
                printf("Enter command (h - help): ");
                fflush(stdout);
            }
        } else {
            printf("\nError: unknown command format\n");
            printf("Correct format: <number>g or <number>G\n");
            printf("Enter command (h - help): ");
            fflush(stdout);
        }
    } else if (last == 'p' && len > 1) {
        // Формат: "<число>.<число>p"
        // Найти точку
        char *dot_pos = strchr(cmd, '.');
        
        if (dot_pos == NULL) 
        {
            printf("\nError: unknown command format for PWM\n");
            printf("Correct format: <t_imp>.<t_pause>p или <t_imp>.<t_pause>P\n");
            printf("Samples: 100.50p, 150.150P, 200.300p\n");
            printf("Enter command (h - help): ");
            fflush(stdout);
            return;
        }
        
        char *endptr;
        uint32_t new_duration = (uint32_t)strtoul(cmd, &endptr, 10);
        
        if (endptr != dot_pos) 
        {
            printf("\nError: uncorrect format of first number\n");
            printf("Enter command (h - help): ");
            fflush(stdout);
            return;
        }

        uint32_t new_period = (uint32_t)strtoul(dot_pos + 1, &endptr, 10);
        
        if (*endptr != 'p' && *endptr != 'P') 
        {
            printf("\nError: unknown command format for PWM(Must be letter p/P)\n");
            printf("Enter command (h - help): ");
            fflush(stdout);
            return;
        }
        
        if (!is_valid_pwm_param(new_duration)) 
        {
            printf("\nError: impulse duration must be within 1-1000000 us\n");
            printf("Enter command (h - help): ");
            fflush(stdout);
            return;
        }
        
        if (!is_valid_pwm_param(new_period)) 
        {
            printf("\nError: Pause duration must be 1-1000000 us\n");
            printf("Enter command (h - help): ");
            fflush(stdout);
            return;
        }
        
        pwm_duration_us = new_duration;
        pwm_period_us = new_period;
        printf("\nOK: PWM params set: t_imp=%u us, t_pause=%u us\n", 
               pwm_duration_us, pwm_period_us);
        send_pwm_burst();
    } else if (last == 's' && len > 1) {
        char *endptr;
        uint32_t new_gpio = (uint32_t)strtoul(cmd, &endptr, 10);
        
        if (*endptr == 's' || *endptr == 'S') 
        {
            if (!is_valid_gpio(new_gpio)) 
            {
                printf("\nError: GPIO%u is not valid\n", new_gpio);
                printf("Available GPIO: 0-15\n");
                printf("Enter command (h - help): ");
                fflush(stdout);
                return;
            }

            if (is_gpio_reserved(new_gpio)) 
            {
                printf("\nError: GPIO%u reserved!\n", new_gpio);
                printf("Enter command (h - help): ");
                fflush(stdout);
                return;
            }
            
            printf("\n");
            deinit_pulse_gpio(current_pulse_gpio);
            
            current_pulse_gpio = new_gpio;
            init_pulse_gpio(current_pulse_gpio);
            
            printf("OK: Current GPIO changed!\n", current_pulse_gpio);
            printf("Enter command (h - help): ");
            fflush(stdout);
        } else {
            printf("\nError: not correct command format!\n");
            printf("Correct format: <number>s или <number>S\n");
            printf("Enter command (h - help): ");
            fflush(stdout);
        }
    } else {
        printf("\nUnknown cmd: '%s'\n", cmd);
        printf("Enter 'h' for help\n");
        printf("Enter command (h - help): ");
        fflush(stdout);
    }
}

void gpio_callback(uint gpio, uint32_t events) {
    if (gpio != BUTTON_GPIO) return;
    
    uint64_t current_time = time_us_64();
    uint64_t debounce_us = DEBOUNCE_MS * 1000;
    
    if ((current_time - last_interrupt_time) < debounce_us) 
    {
        return;
    }
    
    last_interrupt_time = current_time;
    
    if (events & GPIO_IRQ_EDGE_FALL) {
        /* Добавить новую строку перед выводом сообщения */
        printf("\n");
        printf("> Button on GPIO%d pressed!\n", BUTTON_GPIO);
        send_pulse();
    }
}

void init_gpio(void) 
{  
    gpio_init(DEFAULT_PULSE_GPIO);
    gpio_set_dir(DEFAULT_PULSE_GPIO, GPIO_OUT);
    gpio_put(DEFAULT_PULSE_GPIO, 0);
    
    gpio_init(LED_GPIO);
    gpio_set_dir(LED_GPIO, GPIO_OUT);
    gpio_put(LED_GPIO, 0);
}

int main(void) {
    stdio_init_all();

    sleep_ms(2000);
    
    init_gpio();

    printf("\n");
    printf("========================================================\n");
    printf("       PULSE GENERATOR WITH UART CONTROL              \n");
    printf("       Board: RP2040 (YD-RP2040)                      \n");
    printf("========================================================\n");
    printf("\n");
    
    print_help();
    
    while (true) 
    {
        int ch = getchar_timeout_us(100000);
        
        if (ch != PICO_ERROR_TIMEOUT && ch >= 0) 
        {
            char c = (char)ch;
            
            /* Обработка Enter (0x0D) */
            if (c == '\r' || c == '\n') 
            {
                if (input_buffer_pos > 0) 
                {
                    input_buffer[input_buffer_pos] = '\0';
                    printf("\n");
                    process_input(input_buffer);
                    input_buffer_pos = 0;
                }
            }
            /* Обработка Backspace (0x08) */
            else if (c == '\b' || c == 0x7F) 
            {
                if (input_buffer_pos > 0) 
                {
                    input_buffer_pos--;
                    printf("\b \b");
                    fflush(stdout);
                }
            }

            else if (input_buffer_pos < INPUT_BUFFER_SIZE - 1) 
            {
                input_buffer[input_buffer_pos++] = c;
                printf("%c", c);  /*echo*/
                fflush(stdout);
            }
        }
    }
    
    return 0;
}