#ifndef INC_RECORDER_H_
#define INC_RECORDER_H_

#include <stdint.h>

#define REC_LOG_CAPACITY 16U

typedef enum {
  REC_STATE_DISARMED = 0,
  REC_STATE_ARMED    = 1,
  REC_STATE_ALERT    = 2
} RecState;

typedef enum {
  REC_TRIG_NONE  = 0,
  REC_TRIG_SHOCK = 1,
  REC_TRIG_LIGHT = 2,
  REC_TRIG_BOTH  = 3
} RecTrigger;

typedef struct {
  uint16_t id;
  uint32_t uptime_ms;
  RecTrigger trigger;
  uint32_t delta_acc;
  uint16_t ldr;
} RecEvent;

typedef struct {
  RecState state;
  int16_t base_ax;
  int16_t base_ay;
  int16_t base_az;
  uint16_t base_ldr;

  uint32_t shock_thresh;
  uint16_t light_thresh;

  uint32_t last_delta_acc;
  uint16_t last_ldr;

  RecEvent log[REC_LOG_CAPACITY];
  uint8_t log_head;
  uint8_t log_count;
  uint16_t total_events;

  uint8_t btn_prev;
  uint32_t btn_last_ms;
} Recorder;

void rec_init(Recorder *r);
void rec_arm(Recorder *r, int16_t ax, int16_t ay, int16_t az, uint16_t ldr);
void rec_disarm(Recorder *r);
void rec_ack(Recorder *r, int16_t ax, int16_t ay, int16_t az, uint16_t ldr);
void rec_clear_log(Recorder *r);

/* Возвращает 1, если на этом шаге зафиксирован новый инцидент */
uint8_t rec_step(Recorder *r, uint32_t now_ms,
                 int16_t ax, int16_t ay, int16_t az,
                 uint16_t ldr, uint8_t btn_pressed);

const char *rec_state_str(RecState st);
const char *rec_trigger_str(RecTrigger tr);
const RecEvent *rec_get_last_event(const Recorder *r);

#endif /* INC_RECORDER_H_ */