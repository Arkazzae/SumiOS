/* A Bluetooth LE controller as its HCI shows it: Core Specification Vol 4
 * Part E, the commands of a peripheral with one link. It stands at the other
 * end of the rings of vendor/ring.h, takes commands and data and answers like
 * the specification says, and it writes down whatever the host does against
 * it. The test plays the radio: who connects, sends and leaves. */
#pragma once
#include "../vendor/ring.h"
#include <stdbool.h>
#include <stdint.h>

enum { MODEL_HANDLE = 0x0040, MODEL_SENT = 4096, MODEL_LIST = 4 };

typedef struct {
    vh_ring_t *to, *from;
    /* What it is like. model_init() gives the defaults in brackets. */
    uint8_t credits;            /* Num_HCI_Command_Packets in every answer (1) */
    uint16_t acl_size;          /* (251) */
    uint8_t acl_count;          /* (4) */
    int8_t power;               /* dBm, of the advertiser (6) */
    uint8_t commands[64];       /* Supported_Commands (all that it knows) */
    bool played;                /* the test keeps the state itself: nothing is refused for it */
    /* Faults. */
    bool mute;                  /* takes everything, says nothing */
    bool stopped;               /* takes nothing */
    uint16_t refuse;            /* the next command with this opcode gets `status` */
    uint8_t status;
    /* The state that HCI knows. */
    bool advertising, resolving, random;
    uint8_t advertisements;     /* how often it was enabled */
    uint8_t parameters[15], data[32], response[32];
    uint8_t list, peer_irk[16], local_irk[16];
    bool up, ending, encrypted, key_asked, update_asked;
    uint16_t handle;
    uint8_t outstanding;        /* data packets taken and not yet reported as completed */
    bool paced;                 /* Controller to Host flow control */
    uint16_t host_size, host_count, host_used;
    uint64_t mask, le_mask;
    uint8_t allowed;            /* credits that the host has */
    /* What it saw. */
    uint8_t key[16];
    bool key_given;
    unsigned resets, taken;
    uint16_t last;              /* opcode */
    uint8_t sent[MODEL_SENT];   /* the data packets' payload, one after the other */
    unsigned sent_size;
    uint8_t flags;              /* of the last data packet: boundary and broadcast */
    char wrong[200];            /* the first rule that the host broke */
    unsigned wrongs;
    /* Every command, before it is carried out, for tests that keep a list. */
    void (*seen)(const uint8_t *packet, unsigned size);
} hci_model_t;

void model_init(hci_model_t *m, vh_ring_t *to, vh_ring_t *from);
/* Carries out everything that waits. */
void model_run(hci_model_t *m);
/* Any packet, as it is. */
void model_raw(hci_model_t *m, const void *packet, unsigned size);
/* An event, if the host's masks let it through. */
void model_event(hci_model_t *m, uint8_t code, const uint8_t *p, unsigned n);
void model_le_event(hci_model_t *m, uint8_t subevent, const uint8_t *p, unsigned n);

/* The other side of the radio. */
void model_connect(hci_model_t *m, const uint8_t peer[6], uint16_t timeout);
void model_disconnect(hci_model_t *m, uint8_t reason);
bool model_data(hci_model_t *m, uint8_t boundary, const void *data, unsigned size);
void model_completed(hci_model_t *m, uint16_t count);
void model_ask_key(hci_model_t *m, const uint8_t rand[8], uint16_t ediv);
void model_encrypted(hci_model_t *m, uint8_t status);
