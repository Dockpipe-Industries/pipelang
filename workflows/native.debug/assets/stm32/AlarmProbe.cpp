// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Test adapter for ST's startup and the shared PipeLang alarm.
extern "C" {
#include "AlarmProbe.h"
#include "stm32f4xx.h"
#ifdef USE_RTOS
#include "FreeRTOS.h"
#include "task.h"
#endif

extern int64_t nextAlarm(int64_t state, int64_t sample) asm("NativeProof.TelemetryAlarm.Alarm.Next");
extern const unsigned char telemetry_samples[12];
}

static unsigned outputLevel;

static void startBoard(void)
{
    // HSI reset clock. PA2 is USART2 TX (AF7), PA5 is the LED output.
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    __DSB();
    GPIOA->MODER = (GPIOA->MODER & ~((3u << 4) | (3u << 10))) | (2u << 4) | (1u << 10);
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~(15u << 8)) | (7u << 8);
    USART2->BRR = (16000000u + 57600u) / 115200u;
    USART2->CR1 = USART_CR1_UE | USART_CR1_TE;
}

void sendByte(unsigned value)
{
    for (unsigned attempt = 0; attempt < 100000; ++attempt) {
        if (USART2->SR & USART_SR_TXE) {
            USART2->DR = value;
            return;
        }
    }
    __disable_irq();
    for (;;)
        __WFI();
}

static void sendNumber(unsigned value)
{
    for (unsigned divisor = 10000; divisor; divisor /= 10)
        sendByte('0' + (value / divisor) % 10);
}

void failProbe(unsigned line)
{
    __disable_irq();
    sendByte('!');
    sendNumber(line);
    sendByte('\n');
    for (;;)
        __WFI();
}

static void setOutput(unsigned active)
{
    outputLevel = active;
    GPIOA->BSRR = active ? GPIO_BSRR_BS5 : GPIO_BSRR_BR5;
}

int64_t advance(int64_t state, unsigned index)
{
    if (index >= 12)
        failProbe(__LINE__);
    int64_t next = nextAlarm(state, telemetry_samples[index]);
    if (next < 0 || next > 2)
        failProbe(__LINE__);
    setOutput(next == 2);
    sendByte('0' + next);
    return next;
}

[[noreturn]] static void finish(void)
{
    sendByte('\n');
    __disable_irq();
    for (;;)
        __WFI();
}

#ifdef USE_RTOS
enum { workerWords = 256, supervisorWords = 256, sample = 1, cancel = 2 };
static StackType_t workerStack[workerWords];
static StackType_t supervisorStack[supervisorWords];
static StaticTask_t workerStorage;
static StaticTask_t supervisorStorage;
static volatile unsigned cleanups;
static volatile unsigned processed;

extern "C" void vApplicationGetIdleTaskMemory(StaticTask_t **storage, StackType_t **stack, configSTACK_DEPTH_TYPE *words)
{
    static StaticTask_t idleStorage;
    static StackType_t idleStack[configMINIMAL_STACK_SIZE];
    *storage = &idleStorage;
    *stack = idleStack;
    *words = configMINIMAL_STACK_SIZE;
}

extern "C" void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    (void)name;
    failProbe(__LINE__);
}

static void worker(void *argument)
{
    (void)argument;
    int64_t state = 0;
    for (;;) {
        uint32_t command = 0;
        configASSERT(xTaskNotifyWait(0, UINT32_MAX, &command, portMAX_DELAY) == pdTRUE);
        if (command == cancel) {
#ifndef OMIT_CLEANUP
            setOutput(0);
            ++cleanups;
#endif
            vTaskSuspend(NULL);
            failProbe(__LINE__);
        }
        configASSERT(command == sample);
        state = advance(state, processed);
        ++processed;
    }
}

static unsigned stackUsed(TaskHandle_t task, unsigned capacity)
{
    unsigned remaining = uxTaskGetStackHighWaterMark(task);
    configASSERT(remaining >= 32 && remaining < capacity);
    return (capacity - remaining) * sizeof(StackType_t);
}

static unsigned runWorker(unsigned count)
{
    processed = 0;
    unsigned previous = cleanups;
    TaskHandle_t task = xTaskCreateStatic(worker, "alarm", workerWords, NULL, 2, workerStack, &workerStorage);
    configASSERT(task != NULL);
    for (unsigned index = 0; index < count; ++index) {
        // The worker has higher priority and blocks again after every sample.
        vTaskDelay(1);
        configASSERT(eTaskGetState(task) == eBlocked);
        configASSERT(xTaskNotify(task, sample, eSetValueWithoutOverwrite) == pdPASS);
        configASSERT(processed == index + 1);
    }
    configASSERT(outputLevel == (count == 6));
    configASSERT(eTaskGetState(task) == eBlocked);
    configASSERT(xTaskNotify(task, cancel, eSetValueWithoutOverwrite) == pdPASS);
    configASSERT(eTaskGetState(task) == eSuspended);
    if (cleanups != previous + 1 || outputLevel != 0 || processed != count)
        failProbe(9001);
    unsigned used = stackUsed(task, workerWords);
    vTaskDelete(task);
    configASSERT(uxTaskGetNumberOfTasks() == 2);
    return used;
}

static void supervisor(void *argument)
{
    (void)argument;
    sendByte('R');
    TickType_t start = xTaskGetTickCount();
    unsigned first = runWorker(6);
    sendByte('|');
    unsigned second = runWorker(12);
    configASSERT(xTaskGetTickCount() - start >= 18 && cleanups == 2);
    sendByte('|');
    sendNumber(first);
    sendByte(',');
    sendNumber(second);
    sendByte(',');
    sendNumber(stackUsed(NULL, supervisorWords));
    finish();
}
#elif !defined(USE_FRAME_POOL)
static volatile unsigned ticks;
extern "C" void SysTick_Handler(void)
{
    ++ticks;
}
#endif

extern "C" int main(void)
{
    startBoard();
    setOutput(0);
#ifdef USE_RTOS
    configASSERT(xTaskCreateStatic(supervisor, "supervisor", supervisorWords, NULL, 1,
                                   supervisorStack, &supervisorStorage) != NULL);
    vTaskStartScheduler();
    failProbe(__LINE__);
#elif defined(USE_FRAME_POOL)
    runFrameProbe();
    finish();
#else
    sendByte('B');
    if (SysTick_Config(16000))
        failProbe(__LINE__);
    int64_t state = 0;
    for (unsigned index = 0; index < 12; ++index) {
        unsigned before = ticks;
        while (ticks == before)
            __WFI();
        state = advance(state, index);
    }
    finish();
#endif
}
