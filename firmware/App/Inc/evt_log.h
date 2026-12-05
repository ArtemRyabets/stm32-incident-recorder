#ifndef APP_EVT_LOG_H_
#define APP_EVT_LOG_H_

#include <stdint.h>
#include "bus_if.h"

/*
 * Журнал подій із мітками часу МК (методичка ЛР3, §5.2).
 * Події пишуться в кільцевий буфер у RAM і виводяться пізніше командою
 * `evt`, бо блокувальний вивід кожного рядка в USART2 сам займає мілісекунди.
 * Формат виводу — один рядок на подію:  EVT t_us=<мкс> name=<ім'я>
 */

#define EVT_LOG_SIZE 64U

typedef enum {
  EVT_BTN_PRESS = 0,   /* фронт натискання (з переривання EXTI)          */
  EVT_BTN_ACCEPT,      /* rec_step() прийняв натискання                  */
  EVT_BTN_MISSED,      /* кнопку відпущено, а цикл натискання не побачив  */
  EVT_LED_UPDATE,      /* змінився стан світлодіодів                      */
  EVT_ALERT,           /* виявлено інцидент                               */
  EVT_OLED_START,      /* початок довгого оновлення OLED (> 5 мс)         */
  EVT_OLED_DONE,       /* кінець довгого оновлення OLED                   */
  EVT_COUNT
} evt_id_t;

typedef struct {
  uint32_t t_us;
  uint8_t id;
} evt_rec_t;

typedef struct {
  evt_rec_t buf[EVT_LOG_SIZE];
  uint32_t head;      /* індекс наступного запису */
  uint32_t count;     /* кількість записів у буфері (<= EVT_LOG_SIZE) */
  uint32_t dropped;   /* скільки найстаріших записів перезаписано */
} evt_log_t;

void evt_log_init(evt_log_t *l);
void evt_log_add(evt_log_t *l, evt_id_t id, uint32_t t_us);
const char *evt_name(evt_id_t id);
/* Друкує заголовок із версією прошивки і всі записи від найстарішого. */
void evt_log_dump(const evt_log_t *l, const uart_io_t *io, const char *fw_version);

#endif /* APP_EVT_LOG_H_ */