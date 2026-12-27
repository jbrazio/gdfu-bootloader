#ifndef NRF_FICR_H
#define NRF_FICR_H
#include <stdint.h>
typedef struct { uint32_t DEVICEADDR[2]; } NRF_FICR_Type;
typedef struct { uint32_t GPREGRET; } NRF_POWER_Type;
typedef struct { uint32_t CUSTOMER[32]; } NRF_UICR_Type;
extern NRF_UICR_Type *NRF_UICR;
extern NRF_FICR_Type *NRF_FICR;
extern NRF_POWER_Type *NRF_POWER;
#endif
