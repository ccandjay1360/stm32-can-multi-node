#ifndef __LED_H
#define __LED_H

typedef enum {
    OFF = 0,
    ON  = 1,

} LED_State_t;

void LED_Init(void);

void Heart_LED_ON(void);

void Heart_LED_OFF(void);

void Heart_LED_SET(LED_State_t state);

void Heart_LED_Toggle(void);

void Log_LED_ON(void);

void Log_LED_OFF(void);

void Log_LED_SET(LED_State_t state);

void Log_LED_Toggle(void);

#endif
