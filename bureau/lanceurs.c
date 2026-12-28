// Raccourcis vers les logiciels du SSD : fenetres Wayland (run) ou programmes de terminal (term).
#include "wm_int.h"
static const char *const firefox[] = {"atelier", "firefox", NULL};
const App app_firefox = {.img = "firefox", .name = "Firefox", .words = "internet web navigateur", .icon = I_GLOBE, .tile = 0xffd4622a, .id = "firefox", .run = firefox};
const App app_vim = {.img = "vim", .name = "Vim", .words = "editeur texte code", .icon = I_VIM, .tile = 0xff2f7d3b, .term = "vim"};
const App app_emacs = {.img = "emacs", .name = "Emacs", .words = "editeur texte code", .icon = I_EDIT, .tile = 0xff6a55b5, .term = "emacs"};
const App app_python = {.img = "python", .name = "Python", .words = "programmation calcul script", .icon = I_CODE, .tile = 0xff2d6ea8, .term = "python3"};
