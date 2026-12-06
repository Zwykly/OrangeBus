/*
 * Readable names of I-BUS modules and commands, used only in the logs.
 *
 * The list of modules is similar to the one in BlueBus by Ted Salmon.
 * (https://github.com/tedsalmon/BlueBus), firmware/application/lib/ibus.h.
 * Copyright 2018 Ted Salmon, BlueBus License - see THIRD_PARTY_NOTICES.md.
 */

#include "ibus_private.h"
#include "ibus_protocol.h"

/* Short name of every module address used on the I-BUS of the BMW E38, E39,
 * E46 and E53 (the same list as in ibus_protocol.h). */
const char *ibus_device_name(uint8_t addr)
{
    switch (addr) {
    case ORANGEBUS_IBUS_DEV_GM:   return "GM";
    case ORANGEBUS_IBUS_DEV_CDC:  return "CDC";
    case ORANGEBUS_IBUS_DEV_FUH:  return "FUH";
    case ORANGEBUS_IBUS_DEV_CCM:  return "CCM";
    case ORANGEBUS_IBUS_DEV_GT:   return "GT";
    case ORANGEBUS_IBUS_DEV_DIA:  return "DIA";
    case ORANGEBUS_IBUS_DEV_EWS:  return "EWS";
    case ORANGEBUS_IBUS_DEV_CID:  return "CID";
    case ORANGEBUS_IBUS_DEV_MFL:  return "MFL";
    case ORANGEBUS_IBUS_DEV_IHK:  return "IHK";
    case ORANGEBUS_IBUS_DEV_PDC:  return "PDC";
    case ORANGEBUS_IBUS_DEV_RAD:  return "RAD";
    case ORANGEBUS_IBUS_DEV_DSP:  return "DSP";
    case ORANGEBUS_IBUS_DEV_SM0:  return "SM0";
    case ORANGEBUS_IBUS_DEV_SDRS: return "SDRS";
    case ORANGEBUS_IBUS_DEV_CDCD: return "CDCD";
    case ORANGEBUS_IBUS_DEV_NAVE: return "NAVE";
    case ORANGEBUS_IBUS_DEV_IKE:  return "IKE";
    case ORANGEBUS_IBUS_DEV_SES:  return "SES";
    case ORANGEBUS_IBUS_DEV_JNAV: return "JNAV";
    case ORANGEBUS_IBUS_DEV_GLO:  return "GLO";
    case ORANGEBUS_IBUS_DEV_MID:  return "MID";
    case ORANGEBUS_IBUS_DEV_TEL:  return "TEL";
    case ORANGEBUS_IBUS_DEV_TCU:  return "TCU";
    case ORANGEBUS_IBUS_DEV_LCM:  return "LCM";
    case ORANGEBUS_IBUS_DEV_IRIS: return "IRIS";
    case ORANGEBUS_IBUS_DEV_ANZV: return "ANZV";
    case ORANGEBUS_IBUS_DEV_VM:   return "VM";
    case ORANGEBUS_IBUS_DEV_BMBT: return "BMBT";
    case ORANGEBUS_IBUS_DEV_LOC:  return "LOC";
    default: return "???";
    }
}

/* Name of the module that sent a message. */
const char *ibus_describe_src(uint8_t src)
{
    return ibus_device_name(src);
}

/* Name of the module a message is for. */
const char *ibus_describe_dst(uint8_t dst)
{
    return ibus_device_name(dst);
}

/* Short name of the messages we send ourselves; anything else is "OTHER". */
const char *ibus_describe_cmd(uint8_t src, uint8_t dst, uint8_t cmd)
{
    if (src == ORANGEBUS_IBUS_DEV_CDC && dst == ORANGEBUS_IBUS_DEV_RAD && cmd == ORANGEBUS_IBUS_CMD_CDC_RESPONSE)
        return "CDC_STATUS";
    if (src == ORANGEBUS_IBUS_DEV_TEL && cmd == ORANGEBUS_IBUS_TEL_CMD_STATUS)
        return "TEL_STATUS";
    if (src == ORANGEBUS_IBUS_DEV_TEL && cmd == ORANGEBUS_IBUS_TEL_CMD_LED_STATUS)
        return "TEL_LED";
    if (src == ORANGEBUS_IBUS_DEV_TEL && cmd == ORANGEBUS_IBUS_TEL_CMD_TITLE_TEXT)
        return "TEL_TITLE";
    if (src == ORANGEBUS_IBUS_DEV_MID && cmd == ORANGEBUS_IBUS_MID_CMD_SET_MODE)
        return "MID_SET_MODE";
    if (src == ORANGEBUS_IBUS_DEV_MID && dst == ORANGEBUS_IBUS_DEV_RAD)
        return "MID_TEXT";
    if (src == ORANGEBUS_IBUS_DEV_GT && cmd == ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE)
        return "GT_TITLE";
    if (src == ORANGEBUS_IBUS_DEV_GT && cmd == ORANGEBUS_IBUS_CMD_GT_WRITE_ZONE)
        return "GT_ZONE";
    if (src == ORANGEBUS_IBUS_DEV_GT && cmd == ORANGEBUS_IBUS_CMD_GT_WRITE_INDEX)
        return "GT_INDEX";
    if (src == ORANGEBUS_IBUS_DEV_GT && cmd == ORANGEBUS_IBUS_CMD_GT_CLEAR)
        return "GT_CLEAR";
    if (src == ORANGEBUS_IBUS_DEV_RAD && dst == ORANGEBUS_IBUS_DEV_GT && cmd == ORANGEBUS_IBUS_CMD_GT_WRITE_TITLE)
        return "RAD->GT_TITLE(BUS_NAV)";
    if (src == ORANGEBUS_IBUS_DEV_RAD && dst == ORANGEBUS_IBUS_DEV_DSP && cmd == ORANGEBUS_IBUS_DSP_CMD_CONFIG_SET)
        return "DSP_CONFIG";
    return "OTHER";
}
