# Chatty: long texts as MMS

`patch.py` changes `src/mm/chatty-mm-chat.c` of Chatty 0.8.7: a text that does
not fit one SMS (more than 160 characters of plain ASCII, or more than 70
otherwise) is sent as MMS when the account has MMS. `build.sh` builds the
Debian trixie package with the patch in a container
(`docker run --rm -v "$PWD":/w debian:trixie sh /w/build.sh`, result in `out/`).

Why: see "Long texts" in `../docs/VOLTE.md`. Tested on one unit with KT: a
140 character text typed in Chatty went out as MMS and arrived.
