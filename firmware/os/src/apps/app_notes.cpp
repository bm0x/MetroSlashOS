#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/theme_engine.h"
#include "../core/pim_storage.h"

// ============================================================================
// APP MODULE 5: PERSISTENT NOTES EDITOR (MicroSD + NVS)
// ============================================================================

static uint32_t  s_activeNoteId = 1;
static lv_obj_t* s_noteTitleTa = nullptr;
static lv_obj_t* s_noteBodyTa = nullptr;

class NotesApp : public IApp {
public:
  const char* id() const override { return "notes"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    s_noteTitleTa = s_noteBodyTa = nullptr;

    if (PIMStorage::g_notes.empty()) {
      s_activeNoteId = PIMStorage::createNote("Nueva nota", "");
    }
    NoteItem* active = nullptr;
    for (auto& n : PIMStorage::g_notes) {
      if (n.id == s_activeNoteId) { active = &n; break; }
    }
    if (!active) {
      active = &PIMStorage::g_notes[0];
      s_activeNoteId = active->id;
    }

    lv_obj_t* top = UIKit::createAppHeader(parent, "NOTAS", [](lv_event_t*) {
      UIKit::closeModalAndKeyboard();
      UIShell::navigateTo(UIShell::Page::START_TILES);
    });

    lv_obj_t* newBtn = lv_btn_create(top);
    lv_obj_set_size(newBtn, 116, 34);
    lv_obj_align(newBtn, LV_ALIGN_RIGHT_MID, -228, 0);
    UIKit::styleFlatBox(newBtn, th.surface2, th.accent, 2);
    lv_obj_t* nl = lv_label_create(newBtn);
    lv_label_set_text(nl, "+ NUEVA");
    lv_obj_set_style_text_font(nl, &font_sm_12, 0);
    lv_obj_set_style_text_color(nl, UIKit::C(th.accent), 0);
    lv_obj_center(nl);
    lv_obj_add_event_cb(newBtn, [](lv_event_t*) {
      s_activeNoteId = PIMStorage::createNote("Nota nueva", "");
      UIShell::navigateTo(UIShell::Page::NOTES);
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* saveBtn = lv_btn_create(top);
    lv_obj_set_size(saveBtn, 112, 34);
    lv_obj_align(saveBtn, LV_ALIGN_RIGHT_MID, -108, 0);
    UIKit::styleFlatBox(saveBtn, th.accent, th.accent, 2);
    lv_obj_t* sl = lv_label_create(saveBtn);
    lv_label_set_text(sl, "GUARDAR");
    lv_obj_set_style_text_font(sl, &font_sm_12, 0);
    lv_obj_set_style_text_color(sl, UIKit::C(0xFFFFFF), 0);
    lv_obj_center(sl);
    lv_obj_add_event_cb(saveBtn, [](lv_event_t*) {
      if (s_noteTitleTa && s_noteBodyTa) {
        PIMStorage::updateNote(s_activeNoteId, String(lv_textarea_get_text(s_noteTitleTa)), String(lv_textarea_get_text(s_noteBodyTa)));
        UIKit::closeModalAndKeyboard();
        UIKit::showToast("NOTA GUARDADA");
        UIShell::navigateTo(UIShell::Page::NOTES);
      }
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* delBtn = lv_btn_create(top);
    lv_obj_set_size(delBtn, 98, 34);
    lv_obj_align(delBtn, LV_ALIGN_RIGHT_MID, 0, 0);
    UIKit::styleFlatBox(delBtn, th.surface2, th.border, 2);
    lv_obj_t* dl = lv_label_create(delBtn);
    lv_label_set_text(dl, "BORRAR");
    lv_obj_set_style_text_font(dl, &font_sm_12, 0);
    lv_obj_set_style_text_color(dl, UIKit::C(th.muted), 0);
    lv_obj_center(dl);
    lv_obj_add_event_cb(delBtn, [](lv_event_t*) {
      PIMStorage::deleteNote(s_activeNoteId);
      s_activeNoteId = 0;
      UIShell::navigateTo(UIShell::Page::NOTES);
    }, LV_EVENT_CLICKED, nullptr);

    // LEFT: Saved Notes List
    lv_obj_t* list = lv_obj_create(parent);
    lv_obj_set_pos(list, 14, 64);
    lv_obj_set_size(list, 248, 368);
    UIKit::styleFlatBox(list, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(list, 8, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);

    for (const auto& n : PIMStorage::g_notes) {
      bool sel = (n.id == s_activeNoteId);
      lv_obj_t* row = lv_btn_create(list);
      lv_obj_set_size(row, 226, 60);
      UIKit::styleFlatBox(row, sel ? th.surface2 : th.bg, sel ? th.accent : th.border, 2);
      lv_obj_set_style_pad_all(row, 8, 0);
      lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* lt = lv_label_create(row);
      lv_label_set_text(lt, n.title.c_str());
      lv_obj_set_size(lt, 206, 22);
      lv_label_set_long_mode(lt, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(lt, &font_sg_16, 0);
      lv_obj_set_style_text_color(lt, UIKit::C(sel ? th.accent : th.text), 0);
      lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 0);

      lv_obj_t* lp = lv_label_create(row);
      lv_label_set_text(lp, n.body.length() ? n.body.c_str() : "(Nota vacía)");
      lv_obj_set_size(lp, 206, 16);
      lv_label_set_long_mode(lp, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(lp, &font_sm_12, 0);
      lv_obj_set_style_text_color(lp, UIKit::C(th.muted), 0);
      lv_obj_align(lp, LV_ALIGN_BOTTOM_LEFT, 0, 0);

      lv_obj_add_event_cb(row, [](lv_event_t* e) {
        s_activeNoteId = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
        UIShell::navigateTo(UIShell::Page::NOTES);
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)n.id);
    }

    // RIGHT: Note Editor
    lv_obj_t* editor = lv_obj_create(parent);
    lv_obj_set_pos(editor, 274, 64);
    lv_obj_set_size(editor, 512, 368);
    UIKit::styleFlatBox(editor, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(editor, 12, 0);
    lv_obj_remove_flag(editor, LV_OBJ_FLAG_SCROLLABLE);

    s_noteTitleTa = lv_textarea_create(editor);
    lv_obj_set_size(s_noteTitleTa, 484, 44);
    lv_obj_align(s_noteTitleTa, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_textarea_set_one_line(s_noteTitleTa, true);
    lv_textarea_set_placeholder_text(s_noteTitleTa, "Título de la nota...");
    lv_textarea_set_text(s_noteTitleTa, active->title.c_str());
    UIKit::styleFlatBox(s_noteTitleTa, th.bg, th.border, 2);
    lv_obj_set_style_text_color(s_noteTitleTa, UIKit::C(th.accent), 0);
    lv_obj_set_style_text_font(s_noteTitleTa, &font_sg_20, 0);
    lv_obj_add_event_cb(s_noteTitleTa, [](lv_event_t* e) {
      UIKit::attachKeyboard((lv_obj_t*)lv_event_get_target(e), [](lv_obj_t*) {
        if (s_noteTitleTa && s_noteBodyTa)
          PIMStorage::updateNote(s_activeNoteId, String(lv_textarea_get_text(s_noteTitleTa)), String(lv_textarea_get_text(s_noteBodyTa)));
      });
    }, LV_EVENT_FOCUSED, nullptr);

    s_noteBodyTa = lv_textarea_create(editor);
    lv_obj_set_size(s_noteBodyTa, 484, 290);
    lv_obj_align(s_noteBodyTa, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_textarea_set_placeholder_text(s_noteBodyTa, "Toca aquí para escribir tu nota...");
    lv_textarea_set_text(s_noteBodyTa, active->body.c_str());
    UIKit::styleFlatBox(s_noteBodyTa, th.bg, th.border, 2);
    lv_obj_set_style_text_color(s_noteBodyTa, UIKit::C(th.text), 0);
    lv_obj_set_style_text_font(s_noteBodyTa, &font_sg_16, 0);
    lv_obj_add_event_cb(s_noteBodyTa, [](lv_event_t* e) {
      UIKit::attachKeyboard((lv_obj_t*)lv_event_get_target(e), [](lv_obj_t*) {
        if (s_noteTitleTa && s_noteBodyTa)
          PIMStorage::updateNote(s_activeNoteId, String(lv_textarea_get_text(s_noteTitleTa)), String(lv_textarea_get_text(s_noteBodyTa)));
      });
    }, LV_EVENT_FOCUSED, nullptr);
  }

  void onDestroy() override {
    s_noteTitleTa = s_noteBodyTa = nullptr;
  }
};

static NotesApp s_notesApp;
IApp* getNotesApp() { return &s_notesApp; }
