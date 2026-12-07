#!/usr/bin/env python3
"""Chatty: send a text that does not fit one SMS as MMS.

Korean operators have no concatenated SMS: a long text is an "LMS", which is
an MMS with a text part. On the Cosmo (KT) a concatenated SMS even silences
the modem's AT channel (2026-12-07). Run inside the chatty source tree."""
p = "src/mm/chatty-mm-chat.c"; s = open(p).read()
helper = r'''
/* cosmo: TRUE if @message has more text than one SMS carries (160 GSM-7
 * characters, or 70 when anything outside plain ASCII needs UCS-2) and MMS
 * can be used instead. */
static gboolean
mm_chat_text_needs_mms (ChattyMmChat  *self,
                        ChattyMessage *message)
{
  const char *text, *c;
  glong chars;
  gboolean ascii = TRUE;

  text = chatty_message_get_text (message);
  if (!text || !*text)
    return FALSE;
  if (!self->account || !chatty_mm_account_has_mms_feature (self->account))
    return FALSE;

  for (c = text; *c; c++)
    if ((guchar)*c >= 0x80) {
      ascii = FALSE;
      break;
    }
  chars = g_utf8_strlen (text, -1);
  return chars > (ascii ? 160 : 70);
}

static void
mm_chat_send_message_cb (GObject      *object,'''
anchor = '''
static void
mm_chat_send_message_cb (GObject      *object,'''
assert s.count(anchor) == 1
s = s.replace(anchor, helper)
old = "if (self->protocol == CHATTY_PROTOCOL_MMS || files != NULL) {"
assert s.count(old) == 2, s.count(old)
s = s.replace(old, "if (self->protocol == CHATTY_PROTOCOL_MMS || files != NULL ||\n      mm_chat_text_needs_mms (self, message)) {")
open(p, "w").write(s)
print("patched", p)
