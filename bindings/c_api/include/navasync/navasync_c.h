/*
 * NavaSync C ABI — the stable, C-compatible interface of the OMR engine,
 * used by the Flutter application through Dart FFI.
 *
 * Rules of this interface:
 *  - Only C types cross it: opaque handles, fixed-width integers, doubles,
 *    UTF-8 strings and plain structs. No C++ class, STL container or
 *    exception ever crosses it (every entry point catches everything).
 *  - Strings and images returned by the library are owned by the caller and
 *    must be released with ns_string_free() / ns_image_free(). Strings
 *    passed in are only read during the call.
 *  - Functions returning ns_status report failures with a code; the message
 *    of the most recent failure on the calling thread is ns_last_error().
 *  - A session may be used from several threads: one run at a time
 *    (ns_session_run), concurrently with reads (images, JSON, progress) and
 *    ns_session_cancel(). ns_session_destroy() must not race with other
 *    calls on the same session.
 *  - Session handles are validated: a handle that is null, was never
 *    returned by ns_session_create() or was already destroyed is rejected
 *    with NS_ERR_INVALID_ARGUMENT (or the function's neutral value), and
 *    destroying it again is a no-op.
 *
 * Coordinates: recognition results use the deskewed page ("coordinate_space":
 * "deskewed") and additionally the imported page ("original_*" fields); the
 * page JSON holds the 2x3 affine transform between both.
 */
#ifndef NAVASYNC_C_H
#define NAVASYNC_C_H

#include <stdint.h>

#if defined(_WIN32)
#if defined(NAVASYNC_C_BUILD)
#define NS_API __declspec(dllexport)
#else
#define NS_API __declspec(dllimport)
#endif
#else
#define NS_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Version of this ABI; incremented on incompatible changes. */
#define NS_ABI_VERSION 16 /* 2: manual correction; 3: accidental recognition (stage 11);
                             4: barlines and measures (stage 12);
                             5: ledger lines and extended staff geometry (stage 13);
                             6: pitch and octave interpretation (stage 14);
                             7: augmentation dots and durations (stage 15);
                             8: MusicXML preview (step 16.5; additive);
                             9: SVG rendering of the preview (step 16.5.2; additive);
                             10: musical editing of the digital score (step 16.6; additive);
                             11: metronome quarter-note clock, pause/resume,
                                 and score follow plan;
                             12: PDF export (step 21.5; additive);
                             13: microphone pitch detection (step 23; additive);
                             14: real-time performance evaluation (step 24; additive);
                             15: blank score creation and page management
                                 (ns_session_pages; additive);
                             16: selectable evaluation criteria (step 24.5):
                                 ns_practice_config grew by evaluate_pitch and
                                 evaluate_timing, verdict "played" */

typedef int32_t ns_status;

/* Independent sample-clock metronome. One handle per application. Sound output
   uses the PulseAudio simple API on Linux and AAudio on Android (API 26+),
   both loaded at run time; other platforms (and Android 7) report an audio
   error until a native output backend is supplied. All levels are 0..1.
   BPM denotes one denominator note, or one dotted quarter in compound mode. */
typedef struct ns_metronome ns_metronome;
typedef struct ns_metronome_config {
  int32_t bpm, numerator, denominator, compound_pulse, subdivision, sound;
  int32_t mute, visual_only;
  double volume, first_level, beat_level, sub_level;
  int32_t count_in, practice_duration, progress_enabled;
  int32_t progress_start, progress_target, progress_step, progress_measures;
  int32_t group_count;
  int32_t groups[16];
} ns_metronome_config;
typedef struct ns_metronome_state {
  int32_t running, audio_error, bpm, beat, subdivision, measure, counting_in;
  uint64_t serial;
  double elapsed_seconds;
  double heard_quarters; /* audible musical position after count-in; latency estimate on Linux */
  int32_t paused;
} ns_metronome_state;
typedef struct ns_metronome_follow_measure {
  double length_quarters;
  int32_t numerator, denominator, compound_pulse;
} ns_metronome_follow_measure;
NS_API ns_metronome* ns_metronome_create(void);
NS_API void ns_metronome_destroy(ns_metronome* metronome);
NS_API ns_status ns_metronome_configure(ns_metronome* metronome, const ns_metronome_config* config);
NS_API ns_status ns_metronome_start(ns_metronome* metronome);
NS_API void ns_metronome_stop(ns_metronome* metronome);
NS_API void ns_metronome_pause(ns_metronome* metronome);
NS_API void ns_metronome_resume(ns_metronome* metronome);
/* Install an exact measure plan before start. repeat_start/end are zero-based
   half-open measure indices; -1/-1 disables repetition. */
NS_API ns_status ns_metronome_set_follow_plan(ns_metronome* metronome,
    const ns_metronome_follow_measure* measures, int32_t count,
    int32_t repeat_start, int32_t repeat_end);
NS_API ns_status ns_metronome_set_follow_start(ns_metronome* metronome, double quarter);
NS_API ns_status ns_metronome_get_state(ns_metronome* metronome, ns_metronome_state* state);

enum {
  NS_OK = 0,
  NS_ERR_INVALID_ARGUMENT = 1,
  NS_ERR_IO = 2,               /* file missing, unreadable, unsupported or corrupted */
  NS_ERR_UNSUPPORTED = 3,      /* e.g. PDF without PDFium in this build */
  NS_ERR_PROCESSING = 4,       /* an algorithm failed */
  NS_ERR_CANCELLED = 5,
  NS_ERR_STATE = 6,            /* no document, prerequisite missing, busy, ... */
  NS_ERR_INTERNAL = 7
};

/* Processing stages, in pipeline order. Each depends on the previous one. */
enum {
  NS_STAGE_IMPORT = 1,
  NS_STAGE_PREPROCESSING = 2,
  NS_STAGE_DESKEW = 3,
  NS_STAGE_STAFF_DETECTION = 4,
  NS_STAGE_STAFF_REMOVAL = 5,
  NS_STAGE_NOTEHEADS = 6,
  NS_STAGE_STEMS = 7,
  NS_STAGE_BEAMS_FLAGS = 8,
  NS_STAGE_CLEFS = 9,
  NS_STAGE_RESTS = 10,
  NS_STAGE_ACCIDENTALS = 11, /* accidentals, notehead association, key signature context */
  NS_STAGE_BARLINES = 12,    /* barlines, repeat dots, measure reconstruction */
  NS_STAGE_LEDGER_LINES = 13, /* step 14: ledger lines, notehead associations, staff assignment */
  NS_STAGE_PITCH = 14,       /* step 15: pitch, octave, alteration, MIDI of every notehead (derived
                                from the corrected symbols and the musical context; no detection) */
  NS_STAGE_DURATION = 15,    /* step 16: augmentation dot detection (a recognition stage: reruns the
                                recognizer, keeps corrections) and the written duration of every
                                note and rest (derived like pitch) */
  NS_STAGE_COUNT = 15
};

/* Execution state of a stage on one page. */
enum {
  NS_STATE_NOT_STARTED = 0,
  NS_STATE_RUNNING = 1,
  NS_STATE_COMPLETED = 2,
  NS_STATE_FAILED = 3,
  NS_STATE_CANCELLED = 4,
  NS_STATE_UNAVAILABLE = 5, /* cannot run (no document, format not supported) */
  NS_STATE_STALE = 6        /* results discarded after an earlier stage or a
                               parameter changed: requires reprocessing */
};

/* ns_session_run modes. */
enum {
  NS_RUN_UP_TO = 0,  /* run every missing stage up to and including `stage` */
  NS_RUN_SINGLE = 1, /* run only `stage`; its prerequisites must be completed */
  NS_RUN_RERUN = 2   /* discard `stage` and later results, then run `stage` */
};

/* Images that ns_session_image can return. */
enum {
  NS_VIEW_ORIGINAL = 0,          /* imported page (never modified) */
  NS_VIEW_GRAYSCALE = 1,
  NS_VIEW_NORMALIZED = 2,        /* after contrast normalisation */
  NS_VIEW_BINARY = 3,            /* black ink on white */
  NS_VIEW_DESKEWED = 4,          /* deskewed colour/grey page */
  NS_VIEW_DESKEWED_BINARY = 5,
  NS_VIEW_STAFF_OVERLAY = 6,     /* engine-rendered staff detection */
  NS_VIEW_STAFF_MASK = 7,        /* staff line pixels black on white */
  NS_VIEW_STAFF_REMOVED = 8,
  NS_VIEW_REMOVAL_COMPARISON = 9,
  NS_VIEW_NOTEHEADS = 10,        /* engine-rendered recognition overlays */
  NS_VIEW_STEMS = 11,
  NS_VIEW_BEAMS_FLAGS = 12,
  NS_VIEW_CLEFS = 13,
  NS_VIEW_RESTS = 14,
  NS_VIEW_ALL_SYMBOLS = 15,
  NS_VIEW_ACCIDENTALS = 16,      /* accidentals with their notehead links */
  NS_VIEW_BARLINES = 17,         /* barlines (type, id, score) and repeat dots */
  NS_VIEW_MEASURES = 18,         /* measure regions, boundaries and numbers */
  NS_VIEW_LEDGER_LINES = 19,     /* ledger lines (detected/manual/ambiguous), notehead links,
                                    inferred-only ledger positions */
  NS_VIEW_EXTENDED_STAFF = 20,   /* ledger positions per staff and notehead positions */
  NS_VIEW_PITCH = 21,            /* step 15: pitch names by status (needs NS_STAGE_PITCH) */
  NS_VIEW_DURATION = 22,         /* step 16: "C4 Dotted quarter" / "rest Half" by status (NS_STAGE_DURATION) */
  NS_VIEW_AUGMENTATION_DOTS = 23, /* step 16: dots, note links, rejected candidates (NS_STAGE_DURATION) */
  NS_VIEW_COUNT = 24
};

/* JSON documents that ns_session_json can return. */
enum {
  NS_JSON_DOCUMENT = 0,       /* navasync.document_info/1: metadata, pages */
  NS_JSON_PARAMETERS = 1,     /* navasync.parameters/1: every parameter */
  NS_JSON_STATUS = 2,         /* navasync.page_status/1: stage states, times, errors, warnings */
  NS_JSON_PAGE = 3,           /* navasync.page/1: deskew transform, staff geometry (needs staff removal) */
  NS_JSON_SYMBOLS = 4,        /* navasync.symbols/1 (needs a recognition stage) */
  NS_JSON_RELATIONSHIPS = 5,  /* navasync.relationships/1 */
  NS_JSON_REPORT = 6,         /* navasync.recognition_report/1 */
  NS_JSON_CORRECTIONS = 7,    /* navasync.corrections/1: undo/redo state, history, provenance
                                 counts, validation issues and review notes (needs a recognition stage) */
  NS_JSON_CORRECTION_SET = 8, /* navasync.correction_set/1: the page's corrections as a difference
                                 from the automatic result (also while they wait for a re-run) */
  NS_JSON_ACCIDENTALS = 9,     /* navasync.accidentals/1: accidentals with class, staff, notehead,
                                  association status, context, provenance and warnings (needs stage 11;
                                  corrections included) */
  NS_JSON_ACCIDENTAL_ASSOCIATIONS = 10, /* navasync.accidental_associations/1 */
  NS_JSON_ACCIDENTAL_REPORT = 11,       /* navasync.accidental_report/1 */
  NS_JSON_BARLINES = 12,       /* navasync.barlines/1: barlines with type, staves, lines, dots */
  NS_JSON_MEASURES = 13,       /* navasync.measures/1: measures (numbered over the document:
                                  pages before this one must have completed stage 12, otherwise
                                  "numbering_provisional" is true) */
  NS_JSON_SYMBOL_MEASURES = 14, /* navasync.symbol_measures/1: symbol-to-measure associations */
  NS_JSON_BARLINE_REPORT = 15,  /* navasync.barline_report/1 */
  NS_JSON_KEY_SIGNATURES = 16, /* navasync.key_signatures/1 */
  NS_JSON_TIME_SIGNATURES = 17,/* navasync.time_signatures/1 */
  NS_JSON_MUSICAL_CONTEXT = 18,/* navasync.musical_context/1 */
  NS_JSON_SIGNATURE_REPORT = 19,/* navasync.signature_report/1 */
  NS_JSON_CONTEXT_ISSUES = 20, /* unresolved/conflicting contexts */
  /* Step 14 (need stage 13; derived from the corrected graph on every read): */
  NS_JSON_LEDGER_LINES = 21,           /* navasync.ledger_lines/1 */
  NS_JSON_LEDGER_ASSOCIATIONS = 22,    /* navasync.ledger_line_associations/1 */
  NS_JSON_EXTENDED_STAFF_GEOMETRY = 23,/* navasync.extended_staff_geometry/1: staff-relative positions
                                          (bottom line 0, top line 8, ledger lines 10, 12, ... / -2, -4, ...),
                                          residuals, uncertainty, required ledgers (detected|manual|inferred) */
  NS_JSON_STAFF_ASSIGNMENT = 24,       /* navasync.staff_assignment/1: staff candidates per notehead */
  NS_JSON_LEDGER_REPORT = 25,          /* navasync.ledger_line_report/1 */
  /* Step 15 (need NS_STAGE_PITCH; derived from the corrected symbols and
     the document's musical context at every call): */
  NS_JSON_INTERPRETED_NOTES = 26,      /* navasync.interpreted_notes/1 */
  NS_JSON_PITCH_CANDIDATES = 27,       /* navasync.pitch_candidates/1: alternatives of uncertain notes */
  NS_JSON_PITCH_REPORT = 28,           /* navasync.pitch_report/1 */
  NS_JSON_INTERPRETATION_REPORT = 29,  /* navasync.interpretation_report/1 */
  /* Step 16 (need NS_STAGE_DURATION; durations are derived from the
     corrected symbols and context at every call; interpreted notes then
     carry a "duration" object): */
  NS_JSON_AUGMENTATION_DOTS = 30,      /* navasync.augmentation_dots/1: dots, targets, rejected candidates */
  NS_JSON_INTERPRETED_RESTS = 31,      /* navasync.interpreted_rests/1 */
  NS_JSON_DURATION_CANDIDATES = 32,    /* navasync.duration_candidates/1: uncertain notes and rests */
  NS_JSON_DURATION_REPORT = 33,        /* navasync.duration_report/1 */
  NS_JSON_MEASURE_RHYTHM = 34,         /* navasync.measure_rhythm_report/1: capacity and preliminary totals */
  NS_JSON_MUSICAL_DATA = 35            /* navasync.musical_data/1: systems, staves, measures, contexts,
                                          notes and rests in graphical order (for MusicXML preparation) */
};

/* RGBA image, 8 bits per channel, rows of `stride` bytes. */
typedef struct ns_image {
  int32_t width;
  int32_t height;
  int32_t stride;
  uint8_t* pixels;
} ns_image;

typedef struct ns_session ns_session; /* opaque */

/* --- library -------------------------------------------------------------- */

NS_API int32_t ns_abi_version(void);
/* Engine version, e.g. "0.1.0" (static string, do not free). */
NS_API const char* ns_engine_version(void);
/* 1 if PDF import is available in this build. */
NS_API int32_t ns_pdf_supported(void);
/* Message of the last failure on this thread (caller frees); "" if none. */
NS_API char* ns_last_error(void);
NS_API void ns_string_free(char* s);
NS_API void ns_image_free(ns_image* image);
/* Engine log lines since the last call, as a JSON array of
   {"level","component","message"} (caller frees). Keeps the last 2000. */
NS_API char* ns_log_drain(void);
/* 0 trace … 3 warning (default 2 = info) … 5 off. */
NS_API void ns_log_set_level(int32_t level);

/* --- session -------------------------------------------------------------- */

NS_API ns_session* ns_session_create(void);
NS_API void ns_session_destroy(ns_session* session);

/* Open a PDF/PNG/JPEG/TIFF/BMP document (UTF-8 path). Closes the previous one. */
NS_API ns_status ns_session_open(ns_session* session, const char* path);
NS_API ns_status ns_session_close(ns_session* session);
/* Pages of the open document, 0 when none. */
NS_API int32_t ns_session_page_count(ns_session* session);

/* Parameters by dotted name (see NS_JSON_PARAMETERS); values as text:
   numbers, "0"/"1" for flags, option names for enumerations. Changing a
   parameter marks the results of its stage and later stages STALE. */
NS_API ns_status ns_session_set_parameter(ns_session* session, const char* name, const char* value);
NS_API ns_status ns_session_reset_parameters(ns_session* session);

/* Run stages of a page (0-based), see NS_RUN_*. Blocks until done, failed or
   cancelled; call it from a worker thread. */
NS_API ns_status ns_session_run(ns_session* session, int32_t page, int32_t stage, int32_t mode);
/* Request cancellation of the running ns_session_run (thread-safe). The run
   stops before its next stage; a stage that already started completes. */
NS_API void ns_session_cancel(ns_session* session);
/* Discard results of `from_stage` and later stages (page -1 = all pages).
   With `reset` = 1 they become NOT_STARTED, otherwise STALE. */
NS_API ns_status ns_session_invalidate(ns_session* session, int32_t page, int32_t from_stage, int32_t reset);
NS_API int32_t ns_session_stage_state(ns_session* session, int32_t page, int32_t stage);
/* Progress of the current run (thread-safe): returns 1 while running and
   stores the page and stage being processed. */
NS_API int32_t ns_session_progress(ns_session* session, int32_t* page, int32_t* stage);

/* JSON documents (caller frees); NULL on failure (see ns_last_error). */
NS_API char* ns_session_json(ns_session* session, int32_t page, int32_t kind);
/* One effective context at deskewed x in a logical measure. Returns a
   navasync.musical_context/1 document with one context; NULL on error.
   The measure ID is from NS_JSON_MEASURES. Caller frees the string. */
NS_API char* ns_session_context_at(ns_session* session, int32_t page, int32_t staff,
                                   const char* measure_id, double x);
/* Rebuild current context from corrected recognitions; reads remain pure. */
NS_API ns_status ns_session_recalculate_context(ns_session* session, int32_t page);

/* Page images. `max_dimension` > 0 scales the image down so that its larger
   side fits (aspect kept); 0 = full resolution. */
NS_API ns_status ns_session_image(ns_session* session, int32_t page, int32_t view, int32_t max_dimension,
                                  ns_image* out);
/* Small preview of a page rendered at low resolution, without running any
   stage (for page thumbnails): RGBA, the larger side at most max_dimension
   pixels (<= 0: 256). The caller owns *out and frees it with ns_image_free();
   on failure *out is left empty ({0, 0, 0, NULL}). */
NS_API ns_status ns_session_thumbnail(ns_session* session, int32_t page, int32_t max_dimension, ns_image* out);

/* Write the page artifacts of the CLI (processed.png, staff_geometry.json,
   recognition JSON files, and with `debug` the intermediate images, with
   `overlays` the recognition overlays) into `directory`. Needs staff
   removal to be completed. */
NS_API ns_status ns_session_export(ns_session* session, int32_t page, const char* directory, int32_t debug,
                                   int32_t overlays);
/* Write every completed page under directory/page-NNN and a document-level
   musical_context.json. Earlier pages supply inherited context. */
NS_API ns_status ns_session_export_document(ns_session* session, const char* directory,
                                            int32_t debug, int32_t overlays);

/* --- manual correction ---------------------------------------------------
 * Symbols, relationships, overlays and exports of a page reflect its manual
 * corrections. Corrections are refused (NS_ERR_STATE) while a run is in
 * progress, so a background run never overwrites them, and need a completed
 * recognition stage. Request and result formats: see
 * core/include/navasync/correction/correction_json.hpp and docs/correction.md. */

/* Apply a navasync.edit/1 request as one undoable transaction. On success
   *result_json (if not NULL) receives a navasync.edit_result/1 document
   (caller frees). Nothing changes on failure. */
NS_API ns_status ns_session_edit(ns_session* session, int32_t page, const char* request_json, char** result_json);
/* Undo / redo the last correction of a page; *label (if not NULL) receives its
   label (caller frees). NS_ERR_INVALID_ARGUMENT when there is nothing to undo. */
NS_API ns_status ns_session_undo(ns_session* session, int32_t page, char** label);
NS_API ns_status ns_session_redo(ns_session* session, int32_t page, char** label);
/* Corrections are kept when a page is invalidated or processed again: they
   are reconciled with the new automatic result when the run finishes
   (review notes in NS_JSON_CORRECTIONS). Import replaces the page's
   corrections with a navasync.correction_set/1 document (e.g. from a
   project); discard drops them (the automatic result is shown). */
NS_API ns_status ns_session_import_corrections(ns_session* session, int32_t page, const char* correction_set_json);
NS_API ns_status ns_session_discard_corrections(ns_session* session, int32_t page);
/* Proposals computed from the page images without changing anything, e.g.
   {"action":"notehead","point":[x,y],"space":"original"} -> navasync.proposal/1,
   {"action":"accidental","point":[x,y]} (localized accidental detection with
   suggested notehead links) -> navasync.proposal/1.
   Accidentals are corrected with ns_session_edit like every symbol: "add"
   (type "accidental", subtype sharp|flat|natural|double_sharp|double_flat),
   "update" (subtype, bounds, staff_index, verified, attributes "context"
   0 local / 1 key signature / 2 unknown, "courtesy" 0/1), "delete", and
   "relate"/"unrelate" with kind "accidental_notehead" (from the accidental
   to the notehead; "replace": true moves an existing association).
   {"action":"barline","point":[x,y]} or {"action":"barline","from":[x,y],
   "to":[x,y]} runs barline recognition around a click or a drawn line ->
   navasync.proposal/1 with the detected type, staves and, in
   "extra_symbols", its repeat dots (to be added with a "repeat_dot_barline"
   relation to the barline). Barlines are corrected with ns_session_edit:
   "add"/"update" (type "barline", subtype unknown|single|double|final|
   start_repeat|end_repeat|end_start_repeat, bounds, attributes
   "first_staff"/"last_staff", "verified"), "delete"; repeat dots are type
   "repeat_dot". A symbol is pinned to a measure with the attribute
   "measure_anchor" (an x inside the measure; an attribute set to null is
   removed, which unpins it). Measures follow from the
   barlines (NS_JSON_MEASURES), so splitting or merging a measure is adding
   or deleting a barline.
   Key and time signatures (step 13.4.3): {"action":"key_signature"|
   "time_signature","bounds":{x,y,width,height},"space":..., "staff_index":
   optional} runs localized recognition in a drawn region ->
   navasync.proposal/1 whose symbol (method detector|ambiguous|none; value
   "unknown" when nothing is read, never a default) is added with
   ns_session_edit. A signature correction is a symbol of type
   "key_signature" (attributes "fifths" -7..7, "cancelled", "unknown") or
   "time_signature" (subtype numeric|common|cut, attributes "numerator",
   "denominator", "unknown"); both take "courtesy", "repeated",
   "effective_x" (deskewed x where it takes effect), "verification" (1: the
   automatic value confirmed) and "verified". It replaces every automatic
   occurrence it overlaps on its staff; setting "deleted" to 1 makes it a
   tombstone that suppresses them (also after reprocessing). Effective
   occurrences, musical context and exports follow immediately; undo/redo
   and correction sets work as for every symbol.
   Ledger lines (step 14): {"action":"ledger_line","point":[x,y]} or
   {"action":"ledger_line","from":[x,y],"to":[x,y]} (optional "space",
   "staff_index") snaps a click or a drawn line to the nearest ledger
   position of the staff and to the ink there -> navasync.proposal/1 with the
   noteheads it supports as "ledger_line_notehead" links (method "ink" when a
   line was found in the image, "none" otherwise: a forced addition).
   Ledger lines are corrected with ns_session_edit like every symbol: "add"
   (type "ledger_line", bounds, staff_index, attributes "left_x"/"left_y"/
   "right_x"/"right_y" in processed coordinates, "allow_duplicate" to force),
   "update" (bounds to move or resize, staff_index, "verified"), "delete",
   and "relate"/"unrelate" with kind "ledger_line_notehead" (from the ledger
   line to the notehead; many-to-many). A notehead's staff is corrected with
   "update" {"id": "N..", "staff_index": k, "verified": true}: a user-set
   staff is never changed automatically.
   Returns JSON (caller frees) or NULL (see ns_last_error). */
NS_API char* ns_session_assist(ns_session* session, int32_t page, const char* request_json);

/* Recalculate ledger lines on the corrected graph of a page (needs stage 13)
   as one undoable correction. With `redetect` = 1, automatic ledger lines
   that no user edited or verified are detected again from the image using
   the corrected noteheads (ledger lines the user deleted are not re-added);
   with 0, only the notehead associations are recomputed. User-made
   ledger lines and relationships are never removed. *result_json (if not
   NULL) receives {"removed","added","related","unrelated","suppressed",
   "edit": navasync.edit_result/1 or null when nothing changed} (caller
   frees). */
NS_API ns_status ns_session_recalculate_ledger_lines(ns_session* session, int32_t page, int32_t redetect,
                                                     char** result_json);

/* Step 15: the interpreted note of one notehead ("N12") or note
   ("note_N12"): {"format": "navasync.note_pitch/1", "interpreted":
   navasync.interpreted_notes/1 with that note, "candidates":
   navasync.pitch_candidates/1 with its alternatives}. Free with
   ns_string_free; NULL on error (ns_last_error). Needs NS_STAGE_PITCH. */
NS_API char* ns_session_note_pitch(ns_session* session, int32_t page, const char* id);

/* Step 15: manual pitch correction as one undoable correction transaction.
   `request_json`:
     {"notehead": "N12", "action": "set", "step": "F", "octave": 4, "alter": 1}
         explicit override (alter -2..2);
     {"notehead": "N12", "action": "verify"}
         confirms the current pitch (kept even if the interpretation changes);
     {"notehead": "N12", "action": "clear"}
         removes override / verification (automatic interpretation again).
   On success *result_json (may be NULL) receives the navasync.edit_result/1
   document; free it with ns_string_free. Refused (nothing changed): an
   unknown notehead, an invalid pitch, "verify" on an unresolved pitch. */
NS_API ns_status ns_session_pitch_correction(ns_session* session, int32_t page, const char* request_json,
                                             char** result_json);

/* Step 15: recalculates the page's pitch interpretation from the current
   corrected inputs (the JSON documents always reflect them; this refreshes
   the stage summary). *result_json (may be NULL): {"resolved", "ambiguous",
   "unresolved", "manual"} counts. */
NS_API ns_status ns_session_recalculate_pitches(ns_session* session, int32_t page, char** result_json);

/* Step 16: the duration of one note ("N12", "note_N12") or rest ("R3",
   "rest_R3"): {"format": "navasync.event_duration/1", "kind": "note"|"rest",
   "id", "duration": the duration object of interpreted_notes / rests}. Free
   with ns_string_free; NULL on error (ns_last_error). Needs NS_STAGE_DURATION. */
NS_API char* ns_session_event_duration(ns_session* session, int32_t page, const char* id);

/* Step 16: manual duration correction as one undoable correction transaction.
   `request_json` ("symbol" is a notehead "N12" or a rest "R3"):
     {"symbol": "N12", "action": "set", "type": "quarter", "dots": 1,
      "tuplet": {"actual": 3, "normal": 2}, "full_measure": false, "multi_measure": 0}
         explicit override (type breve, whole, half, quarter, eighth, 16th,
         32nd, 64th, 128th; dots 0..3; tuplet, full_measure and, for a
         rest, multi_measure (2..999 measures) optional);
     {"symbol": "N12", "action": "verify"}   confirms the current duration;
     {"symbol": "N12", "action": "clear"}    automatic interpretation again;
     {"symbol": "N12", "action": "add_dot"}  adds an augmentation dot after
         the note or rest (after its last dot), linked to it;
     {"dot": "P3", "action": "delete_dot"}   deletes a dot;
     {"dot": "P3", "symbol": "N12", "action": "associate_dot"}  links a dot
         to that note or rest only.
   On success *result_json (may be NULL) receives navasync.edit_result/1;
   free it with ns_string_free. Invalid requests change nothing. */
NS_API ns_status ns_session_duration_correction(ns_session* session, int32_t page, const char* request_json,
                                                char** result_json);

/* Step 16.6: musical editing of the page's notes and rests (needs the
   'duration' stage). Events are named by their symbol ids: "N12"
   (recognised note), "R3" (recognised rest), "E5" (inserted note or rest;
   no image evidence). Each request is ONE correction transaction (one
   undo/redo step, persisted and kept across recognition reruns); invalid
   requests change nothing, a multi-event operation is all or nothing.
   request_json {"op": ..., "validate_only": bool, "label": "..."}:
     list                             → navasync.music_events/1 (every note
                                        and rest with pitch, duration,
                                        staff, measure, order, context);
     insert_note {staff, measure_id, after|before: id (optional; none: at
         the end), position (staff position, bottom line 0, with the clef in
         effect) | step + octave, accidental: context|none|sharp|flat|natural|
         double_sharp|double_flat | alter, type, dots, tuplet {actual, normal}};
     insert_rest {staff, measure_id, after|before, type, dots, full_measure};
     delete {events: [...]};
     set_pitch {events, step, octave, alter | accidental};
     move {events, diatonic: n | semitones: n | octaves: n,
         accidental_policy: context (default; key and measure) | keep};
     set_accidental {events, accidental: sharp|flat|natural|double_sharp|
         double_flat|none (none: from the key and the measure)};
     set_duration {events, type, dots, tuplet (null removes)};
     replace {event, with: {kind: note|rest, ...as insert}};
     verify {events};  restore {events} (automatic reading of recognised
         events); reset_edits {confirm: true} (removes inserted events and
         pitch/duration/accidental edits of the page).
   Nothing is guessed: an unknown clef or key asks for an explicit pitch or
   accidental. *result_json (may be NULL): navasync.music_edit/1 {op, label,
   created, changed, deleted, warnings, validated_only}. Free with
   ns_string_free.
   Step 16.7 (additive, ABI unchanged) — musical clipboard:
     copy {events} → navasync.music_clipboard/1 {format, source_page,
         counts {notes, rests, measures, staves}, events: [{kind, step,
         octave, alter, written_accidental, type, dots, tuplet, full_measure,
         measure_index (relative ordering across measures), staff_in_system,
         page, x, chord (group number or null)}]}. No ids, image boxes or
         confidences; nothing changes and no history entry is created.
         Multi-measure rests and notes without pitch or duration are refused;
     cut {events} → one step: the clipboard is built, then the events are
         deleted; the result has "clipboard";
     paste {clipboard, mode: insert (default) | replace, destination {staff,
         measure_id, after | before: id | position: start | end} (insert),
         replace: [ids] (replace; the passage takes the place of the first
         replaced event), at_pitch {step, octave, alter} (optional: the first
         copied note lands there, the others keep their intervals)} → new
         inserted events "E..." (pitch, written accidental, duration,
         chord groups remapped); relative measures and staves are kept and
         must exist at the destination. The result adds "diagnostics":
         [{measure_id, staff_index, measure_index, status, message}] for the
         affected staff-measures (never fixed automatically);
     duplicate {events, destination (optional; default after the last
         selected event)} → like copy + paste;
     validate_clipboard {clipboard}.
   Step 16.9 (additive, ABI unchanged) — inserted staff lines. An inserted
   staff line (system) is a correction of the page: an "E" symbol with
   subtype "system" carrying its staves, measures and its own clef/key/time
   (absent = inherited from the music before it). Its staves get synthetic
   staff indices after the detected ones (stable), its measures the ids
   "ME<id>m<k>"; notes and rests are edited on it with the ops above.
     list_systems → navasync.staff_lines/1 {systems: [{position, system_index,
         inserted, id (null: scanned line), order, staves, measures [{id,
         logical_index}], events, start_context, end_context ({clefs[],
         fifths, time {beats, beat_type, symbol}}, null = unknown),
         settings (inserted lines; null entries = inherited)}]} in page order;
     insert_system {position: start|end|above|below, system_index | system
         (id) | measure_id (anchor of above/below), count (1..32), measures
         (1..64, default 4), staves (default: as the anchor or 1), clefs [],
         fifths, time {beats, beat_type, symbol: numeric|common|cut}};
     delete_system {system | systems [], confirm (needed when it holds notes
         or rests)} (scanned lines are refused);
     set_system_measures {system, measures, confirm};
     insert_measure {system, at | before | after};
     delete_measure {system, measure_id, confirm} (one measure remains);
     set_system_context {system, clefs, fifths, time} (null = inherited).
   Pitch is absolute (C4 stays C4 in any clef); no onsets or voices are
   invented.
   Step 17 (additive, ABI unchanged) — chords and voices. list adds per
   event: voice (1..), onset ("3/2" quarter notes from the measure start),
   event_id, chord_id (null for single notes), chord_members [ids, lowest
   pitch first], chord_source (stem | manual | alignment), chord_confidence,
   voice_source (single | stem | beam | pitch | rest_position | overlap |
   manual), voice_confidence, voice_ambiguous, manual_voice, stem_direction.
   insert_note / insert_rest accept "voice"; set_duration on a chord member
   changes the whole chord. New ops (one undo step each):
     add_to_chord {event, position | step+octave, accidental} → a note with
         the event's onset, duration and voice (duplicate pitches refused);
     make_chord {events} (notes of one staff and measure, one duration);
     separate_from_chord {events, voice (optional)};
     set_voice {events, voice (1..16) | null = automatic} (whole chords move).
   The clipboard keeps voice and onset; paste restores them. */
NS_API ns_status ns_session_music_edit(ns_session* session, int32_t page, const char* request_json,
                                       char** result_json);

/* Blank score creation and page management (ABI 15). request_json is
   {"op": ..., ...}; *result_json receives navasync.pages/1 {"op", "label",
   "focus" (page to show), "blank_score", "page_count", "pages": [{"index",
   "uid" (stable while pages move), "source" (page of the imported document,
   -1 for a blank page), "blank", "events" (notes and rests), "settings" and
   "width_mm"/"height_mm" (blank pages)}], "can_undo", "can_redo",
   "undo_label", "redo_label"}; free it with ns_string_free.
   A blank page has no image and is never recognised: every stage is
   completed with empty results, and its staves are Step 16.9 inserted staff
   lines (one engine transaction made its baseline, so not undoable). Notes
   are entered with ns_session_music_edit as on any page.
   Page settings ("page", navasync.blank_page/1; every field optional):
     {"instrument": "Piano", "staff_type": "grand_staff" | "treble" | "bass" |
      "custom", "clefs": ["treble", "bass"] (custom: any clefs, 1..8 staves),
      "fifths": -7..7, "time": {"beats", "beat_type", "symbol": "numeric" |
      "common" | "cut"}, "systems": 1..12 (staff lines per page),
      "measures": 1..16 (per staff line), "paper": "a4" | "letter" | "a3" |
      "a5" | "legal" | "tabloid", "orientation": "portrait" | "landscape",
      "inherit": true (insert_blank default: the clefs, key and time follow
      the previous page when they are the same)}.
   Operations:
     new_score {page, pages (1..64)} — closes the document and creates a
         score of blank pages (no document; ns_session_open is not needed);
     restore {pages: [{"source": k} | {"blank": settings}]} — rebuilds a
         saved page order right after opening (or on an empty session);
         blank pages start empty (import their corrections afterwards);
     list;
     insert_blank {index (0..page_count; default: at the end), page};
     duplicate {index} — the copy follows the page (its corrections, not
         its edit history);
     delete {index, confirm (needed when the page holds notes or rests)};
     move {from, to};
     undo / redo — of the page operations above (one step each).
   Each page keeps its corrections and edit history (ns_session_undo...)
   wherever it moves. Page indices in other calls are positions in this
   list. Preview requests (ns_session_preview_musicxml, render) gain
   "staff_group": "brace" | "none" (default: brace for a score of blank
   grand-staff pages), "merge_parts" (one part with several staves, for
   MusicXML files) and "instrument_name"; a blank page starts a new page,
   and a score of blank pages is rendered with its encoded system and page
   breaks ("page_breaks": "encoded" | "auto"). */
NS_API ns_status ns_session_pages(ns_session* session, const char* request_json, char** result_json);

/* Step 16: recalculates the page's durations from the current corrected
   inputs. *result_json (may be NULL): {"notes": {"resolved", "ambiguous",
   "unresolved", "unsupported"}, "rests": {...}, "manual", "measures":
   {status: count}}. */
NS_API ns_status ns_session_recalculate_durations(ns_session* session, int32_t page, char** result_json);

/* Step 16.5: basic MusicXML 4.0 preview generated from the corrected data
   (notes with pitch and duration, rests, clefs, keys, meters, barlines).
   page >= 0: that page; page == -1: every page whose 'duration' stage
   completed, in order (other pages are listed in the report's warnings).
   request_json (may be NULL): {"policy": "draft" | "strict", "title": "...",
   "omission_marks": true | false (draft: "N omitted" above staff-measures
   that lost events; default true; the report lists the omissions either way),
   "color_provisional": true | false (draft: colours provisional events;
   false gives a clean black score; the map still flags them)}.
     draft  — every event with a known pitch and duration; measures whose
              rhythm is not complete (incomplete, overfilled, not_sequential,
              unknown meter) or that lost events are marked provisional and
              their notes coloured;
     strict — only complete staff-measures whose events are all resolved.
   Nothing is invented (no default clef, key or meter; no placeholder notes);
   omitted events and missing contexts are listed in the report. The
   recognition state is never modified.
   *result_json receives {"format": "navasync.preview/1", "status":
   "complete" | "partial" | "empty", "musicxml": "<?xml ...", "source_map":
   navasync.preview_source_map/1 (MusicXML id → note / rest / notehead,
   page, system, staff, measure ids), "report": navasync.preview_export_report/1};
   free it with ns_string_free.
   Step 16.7 (additive): "layout": {"measures_per_system": 0 (automatic) |
   1..64, "breaks": ["p<page>:<measure id>", ...] (a system starts there),
   "system_overrides": {"p<page>:<measure id>": n} (a system starting at that
   measure holds n measures), "measure_numbers": true | false}. Precedence:
   manual break > override > measures_per_system > automatic. Written as
   MusicXML <print new-system="yes"/> (replacing the scanned system breaks
   when a fixed layout or breaks are requested) and <measure-numbering>; the
   musical content is unchanged. The report gains "layout" {mode,
   measures_per_system, measure_numbers, manual_breaks,
   requested_system_starts (1-based columns)}. Invalid layouts are refused. */
NS_API ns_status ns_session_preview_musicxml(ns_session* session, int32_t page, const char* request_json,
                                             char** result_json);

/* Step 16.5: writes preview_score.musicxml, preview_source_map.json and
   preview_export_report.json (UTF-8) into directory (created if needed).
   Same page and request as ns_session_preview_musicxml. */
NS_API ns_status ns_session_export_preview(ns_session* session, int32_t page, const char* request_json,
                                           const char* directory);

/* Step 16.5.2: renders the MusicXML preview to SVG with the built-in
   renderer (Verovio; offline). page and request as for
   ns_session_preview_musicxml, plus render options (all optional):
   {"page_width": 2100, "page_height": 2970 (tenths of mm), "scale": 40
    (percent), "margin_top"/"margin_bottom"/"margin_left"/"margin_right": 50,
    "spacing_staff", "spacing_system" (0..48), "adjust_page_height": false,
    "font": "Leipzig", "resource_path": renderer data directory}.
   The result is kept by the session (replacing the previous one; cleared by
   open and close) for the functions below. *result_json receives
   {"format": "navasync.preview_render/1", "status": "rendered" | "empty",
    "revision": content hash of the MusicXML, "page_count",
    "manifest": navasync.preview_render_manifest/1, "map":
    navasync.preview_render_map/1 (MusicXML id = SVG id → native note / rest /
    notehead ids, rendered page, bounding box), "report":
    navasync.preview_render_report/1}. "empty": nothing was exported (e.g. a
   strict export without events), no pages. NS_ERR_UNSUPPORTED when the
   engine was built without a renderer; NS_ERR_IO when its resources (fonts)
   are missing; NS_ERR_INVALID_ARGUMENT for invalid options. 
   Step 16.7: with a "layout" the renderer honours the encoded system
   breaks; when a fixed number of measures per system does not fit, the
   layout page is widened (up to 2x, in steps of 5/4) rather than the music
   changed ("layout": {"fit": "none"} disables this). The report gains
   "systems": [{page, measures: [columns]}] and "layout": {breaks,
   page_width, requested_page_width, page_width_adjusted,
   requested_system_starts, actual_system_starts, requested_exact,
   requested_achieved}. */
NS_API ns_status ns_session_render_preview(ns_session* session, int32_t page, const char* request_json,
                                           char** result_json);
/* Pages of the last render; -1 when nothing was rendered. */
NS_API int32_t ns_session_rendered_page_count(ns_session* session);
/* SVG of rendered page page_number (1-based) of the last render; free with ns_string_free. */
NS_API ns_status ns_session_rendered_svg(ns_session* session, int32_t page_number, char** svg);
enum { NS_RENDER_MANIFEST = 0, NS_RENDER_MAP = 1, NS_RENDER_REPORT = 2 };
/* Manifest, map or report of the last render (kind NS_RENDER_*). */
NS_API ns_status ns_session_rendered_json(ns_session* session, int32_t kind, char** json);
/* Renders (as ns_session_render_preview) and writes preview_score.musicxml,
   preview_source_map.json, preview_export_report.json,
   preview_page_NNN.svg, preview_render_manifest.json, preview_render_map.json
   and preview_render_report.json into directory. */
NS_API ns_status ns_session_export_rendered_preview(ns_session* session, int32_t page, const char* request_json,
                                                    const char* directory);

/* --- Step 21.5: PDF export ------------------------------------------------------ */

/* Renders the current edited score for export, as ns_session_render_preview
   (same request, plus "composer", and "header"/"footer": "auto" | "none" |
   "encoded" | "always"), but does NOT replace the session's kept render, and
   returns the SVG pages: {"format": "navasync.export_render/1", ... the
   fields of navasync.preview_render/1 ..., "svg": [page 1, page 2, ...]}.
   Nothing in the session's musical data changes. Free with ns_string_free. */
NS_API ns_status ns_session_render_export(ns_session* session, int32_t page, const char* request_json,
                                          char** result_json);

/* Writes svg_pages[0..page_count) (rendered score pages, optionally with an
   annotation layer composed in) as a vector PDF to path (written to
   "path.part" and renamed: a failure leaves no partial file). request_json:
   {"paper": "a4" | "a3" | "letter", "orientation": "portrait" | "landscape"
    (or "page_width_pt" and "page_height_pt"), "page_numbers": false,
    "page_number_format": "{n} / {N}", "page_number_offset_pt": 20,
    "page_number_size_pt": 9, "fonts": {"serif", "serif_bold",
    "serif_italic", "serif_bold_italic", "sans", "music": TrueType paths}}.
   Fonts are embedded (CID, Unicode). *report_json (may be NULL) receives
   navasync.pdf_export/1: {pages, paths, texts, bytes, skipped: {element:
   count}, warnings: [...]}; unsupported SVG is counted there, never
   dropped silently. NS_ERR_UNSUPPORTED without PDFium; NS_ERR_IO when the
   file cannot be written; NS_ERR_INVALID_ARGUMENT for invalid SVG or options. */
NS_API ns_status ns_pdf_write(const char* request_json, const char* const* svg_pages, int32_t page_count,
                              const char* path, char** report_json);
/* Page count of a PDF file; -1 on error (ns_last_error). */
NS_API int32_t ns_pdf_file_page_count(const char* path);
/* Renders page (0-based) of a PDF file for preview: RGBA, the larger side
   max_dimension pixels (16..8192), white background. Free with ns_image_free. */
NS_API ns_status ns_pdf_render_file_page(const char* path, int32_t page, int32_t max_dimension, ns_image* out);

/* --- microphone pitch detection (step 23) ------------------------------------
 *
 * A pitch detector analyses mono PCM, either captured from the microphone on
 * the engine's own threads (ns_pitch_start / ns_pitch_stop) or submitted by
 * the caller (ns_pitch_submit: files, tests). It produces frame estimates
 * and, separately, aggregated note events (experimental onset/offset). The
 * caller polls them; queues are bounded (oldest dropped and counted).
 *
 * Threads: microphone blocks are read on a capture thread and analysed on an
 * analysis thread; a bounded block queue joins them (overflow drops the
 * oldest block and counts an overrun). All ns_pitch_* calls on one handle
 * may come from any thread; ns_pitch_destroy() must not race with them.
 * Handles are validated like sessions (null / unknown / destroyed handles
 * are rejected with NS_ERR_INVALID_ARGUMENT or a neutral value).
 *
 * Privacy: audio is processed in memory only; no audio is stored or sent.
 * Capture backends (loaded at run time): PulseAudio on Linux, AAudio on
 * Android 8+ (the app must hold RECORD_AUDIO). Elsewhere ns_pitch_start()
 * returns NS_ERR_UNSUPPORTED.
 */
typedef struct ns_pitch_detector ns_pitch_detector; /* opaque */

enum { NS_PITCH_YIN = 0, NS_PITCH_MPM = 1 };
/* Frame status. */
enum {
  NS_PITCH_SILENCE = 0,
  NS_PITCH_NOISE = 1,
  NS_PITCH_LOW_CONFIDENCE = 2,
  NS_PITCH_UNSTABLE = 3,
  NS_PITCH_STABLE = 4
};
/* Capture status. */
enum {
  NS_CAPTURE_IDLE = 0,
  NS_CAPTURE_RUNNING = 1,
  NS_CAPTURE_INTERRUPTED = 2, /* the stream failed or the device went away */
  NS_CAPTURE_ERROR = 3,       /* the stream could not be opened */
  NS_CAPTURE_UNSUPPORTED = 4
};

typedef struct ns_pitch_config {
  int32_t algorithm;          /* NS_PITCH_YIN / NS_PITCH_MPM */
  int32_t sample_rate;        /* requested capture rate, or rate of submitted samples */
  int32_t window_size;        /* samples; 0 = automatic from min_frequency_hz */
  int32_t hop_size;           /* samples; 0 = automatic (window / 4) */
  int32_t capture_block;      /* frames per microphone read (64..8192) */
  int32_t smoothing_frames;   /* median smoothing, 1..9 */
  int32_t stability_frames;   /* 1..16 */
  int32_t prefer_flats;       /* note names with flats */
  int32_t unprocessed_input;  /* ask for input without AGC / noise suppression */
  int32_t reserved;
  double min_frequency_hz;
  double max_frequency_hz;
  double reference_a4;
  double silence_threshold_db; /* RMS dBFS */
  double noise_margin_db;
  double confidence_threshold; /* 0..1 */
  double stability_cents;
  double min_note_ms;
  double release_ms;
  double reattack_db;
} ns_pitch_config;

typedef struct ns_pitch_frame {
  int64_t index;
  double timestamp_ms;      /* centre of the analysis window, ms since the stream start */
  double frequency_hz;      /* smoothed; 0 when unvoiced */
  double raw_frequency_hz;  /* algorithm output; 0 when not analysed */
  double cents;
  double confidence;
  double level_db;
  double peak;
  double noise_floor_db;
  double processing_ms;
  double latency_ms;        /* estimated capture-to-result latency; -1 unknown */
  int32_t status;           /* NS_PITCH_SILENCE .. NS_PITCH_STABLE */
  int32_t voiced;
  int32_t midi;             /* -1 when unvoiced */
  int32_t octave;
  int32_t clipped;
  int32_t octave_corrected;
  int32_t algorithm;
  int32_t reserved;
  char note_name[8];        /* "A4", "C#5"; "" when unvoiced */
} ns_pitch_frame;

typedef struct ns_pitch_note_event {
  int64_t id;
  double onset_ms;
  double offset_ms;
  double duration_ms;
  double average_frequency_hz;
  double average_confidence;
  double average_cents;
  double stability_cents;   /* standard deviation of the frames' cents */
  double peak_level_db;
  int32_t midi;
  int32_t octave;
  int32_t frame_count;
  int32_t reattack;
  int32_t open;             /* still sounding (ns_pitch_current_note) */
  int32_t reserved;
  char note_name[8];
} ns_pitch_note_event;

typedef struct ns_pitch_state {
  int32_t listening;
  int32_t capture_status;   /* NS_CAPTURE_* */
  int32_t algorithm;
  int32_t window_size;
  int32_t hop_size;
  int32_t sample_rate;      /* effective analysis rate */
  int64_t frames;
  int64_t voiced_frames;
  int64_t stable_frames;
  int64_t note_events;
  int64_t octave_corrections;
  int64_t overruns;         /* microphone blocks dropped: analysis too slow */
  int64_t dropped_results;  /* frames / events dropped: not polled in time */
  int64_t invalid_samples;
  int64_t clipped_frames;
  double elapsed_ms;
  double average_processing_ms;
  double max_processing_ms;
  double capture_latency_ms; /* input buffering reported by the platform; -1 unknown */
  double level_db;
  double noise_floor_db;
  double cpu_load;          /* analysis time / audio time */
} ns_pitch_state;

NS_API void ns_pitch_default_config(ns_pitch_config* out);
NS_API ns_pitch_detector* ns_pitch_create(void);
/* Stops capture, joins the threads and frees the handle; a second call is a no-op. */
NS_API void ns_pitch_destroy(ns_pitch_detector* detector);
/* Validates and applies a configuration (resets the analysis; capture
   settings take effect at the next start). NS_ERR_INVALID_ARGUMENT with the
   reason in ns_last_error() when invalid. */
NS_API ns_status ns_pitch_configure(ns_pitch_detector* detector, const ns_pitch_config* config);
NS_API ns_status ns_pitch_get_config(ns_pitch_detector* detector, ns_pitch_config* out);
/* Input device for the next start: an id from ns_pitch_input_devices_json()
   (Linux) or an Android AudioDeviceInfo id; NULL or "" = system default. */
NS_API ns_status ns_pitch_set_input_device(ns_pitch_detector* detector, const char* device_id);
/* 1 when this build has a microphone backend for the platform. */
NS_API int32_t ns_pitch_capture_supported(void);
/* JSON (caller frees): {"backend": "pulseaudio", "devices": [{"id","name","default"}]}. */
NS_API char* ns_pitch_input_devices_json(void);
/* JSON array (caller frees) of {"id","key","name","description","realtime","polyphonic"}. */
NS_API char* ns_pitch_algorithms_json(void);
/* Opens the microphone and starts the capture and analysis threads.
   NS_ERR_UNSUPPORTED without a backend, NS_ERR_IO when the device cannot be
   opened (no permission, no device), NS_ERR_STATE when already listening. */
NS_API ns_status ns_pitch_start(ns_pitch_detector* detector);
/* Stops listening and releases the microphone (blocks until the threads end). */
NS_API void ns_pitch_stop(ns_pitch_detector* detector);
/* Clears analysis history, queued results and statistics. */
NS_API ns_status ns_pitch_reset(ns_pitch_detector* detector);
/* Analyses samples synchronously (not while listening: NS_ERR_STATE).
   timestamp_ns: steady-clock capture time of the first sample, or -1. */
NS_API ns_status ns_pitch_submit(ns_pitch_detector* detector, const float* samples, int32_t count, int64_t timestamp_ns);
/* Ends a sounding note (end of submitted audio). */
NS_API ns_status ns_pitch_finish(ns_pitch_detector* detector);
/* Moves up to `capacity` queued results into `out`, oldest first; returns
   the number written, -1 for an invalid handle or arguments. */
NS_API int32_t ns_pitch_read_frames(ns_pitch_detector* detector, ns_pitch_frame* out, int32_t capacity);
NS_API int32_t ns_pitch_read_events(ns_pitch_detector* detector, ns_pitch_note_event* out, int32_t capacity);
/* 1 and the sounding note in *out, 0 when none, -1 on error. */
NS_API int32_t ns_pitch_current_note(ns_pitch_detector* detector, ns_pitch_note_event* out);
/* The newest `count` analysed samples (oldest first, zero padded); returns count or -1. */
NS_API int32_t ns_pitch_read_waveform(ns_pitch_detector* detector, float* out, int32_t count);
NS_API ns_status ns_pitch_get_state(ns_pitch_detector* detector, ns_pitch_state* out);
/* Diagnostics as JSON (caller frees): configuration, statistics, capture
   backend and input path, last capture error. */
NS_API char* ns_pitch_diagnostics_json(ns_pitch_detector* detector);
/* Musical description of a frequency (fills frequency_hz, midi, octave,
   cents, note_name; voiced = 0 when the frequency is not positive). */
NS_API ns_status ns_pitch_describe_frequency(double frequency_hz, double reference_a4, int32_t prefer_flats,
                                             ns_pitch_frame* out);

/* ===================================================================== */
/* Step 24 — real-time performance evaluation                            */
/* ===================================================================== */
/*
 * A practice session evaluates a monophonic performance against the expected
 * notes of the Digital Score. It does not capture audio itself: attached to
 * a pitch detector (ns_practice_attach), it receives that detector's frames
 * and notes from the step 23 analysis thread, and it reads the score clock
 * (audible position, count-in, pause) from an attached metronome running the
 * Follow Score plan. Without a metronome, clock samples are submitted with
 * ns_practice_submit_clock (tests, files).
 *
 * Time base: milliseconds since ns_practice_start on the steady clock when
 * the detector's samples carry timestamps (live capture); otherwise the
 * detector's stream time (ns_pitch_submit with timestamp -1).
 *
 * Only one session can be attached to a detector, and only one detector can
 * listen to the microphone at a time. The attached detector cannot be
 * reconfigured or reset (NS_ERR_STATE). Nothing is recorded or stored:
 * results stay in memory until the session is destroyed.
 *
 * Results carry a revision: ns_practice_read_results returns the notes that
 * changed after a given revision. A result is provisional until `final`.
 * Verdict codes are listed in ns_practice_verdict_keys_json().
 */
typedef struct ns_practice ns_practice; /* opaque */

typedef struct ns_practice_expected_note {
  char key[64];                  /* stable score symbol id ("page|symbol") */
  char exclusion[64];            /* why it is not evaluated ("" if evaluable) */
  int32_t measure;               /* number shown in the score */
  int32_t measure_index;
  int32_t rest;
  int32_t midi;                  /* sounding pitch, -1 unknown */
  int32_t evaluable;
  int32_t tie_or_repeat_ambiguous;
  int32_t duration_estimated;
  double onset_quarters;         /* score position, quarter notes */
  double duration_quarters;
} ns_practice_expected_note;

typedef struct ns_practice_measure {
  int32_t number;
  double start_quarters, length_quarters;
  double ms_per_quarter;         /* at the session tempo */
  double beat_quarters;          /* local metronome pulse */
} ns_practice_measure;

typedef struct ns_practice_config {
  int32_t mode;                  /* 0 guided, 1 free (experimental) */
  int32_t score_aware;           /* octave/harmonic resolution with acoustic evidence */
  int32_t reject_metronome_clicks;
  int32_t evaluate_duration;     /* criterion: held length (guided only; default 0) */
  double reference_a4;
  double timing_tolerance_beats, timing_tolerance_min_ms, timing_tolerance_max_ms;
  double significant_timing_factor;
  double search_window_beats, search_window_max_ms;
  double intonation_excellent_cents, intonation_good_cents, intonation_fair_cents;
  double duration_tolerance, duration_tolerance_min_ms;
  double min_confidence;
  double latency_compensation_ms; /* subtracted from detected times */
  double weight_pitch, weight_rhythm, weight_intonation, weight_duration;
  double extra_penalty_scale, extra_penalty_max;
  int32_t min_evaluated_notes, min_metric_notes;
  double min_coverage;
  int32_t evaluate_pitch;        /* criterion: played pitch (default 1) */
  int32_t evaluate_timing;       /* criterion: note onset (guided only; default 1) */
} ns_practice_config;

/* Criteria (evaluate_pitch / _timing / _duration) are independent; at least
   one must be set, and free mode needs pitch. A disabled criterion produces
   no verdict ("not_evaluated"; a played note is "played" when pitch is off),
   no errors and no weight. With duration off, results become final without
   waiting for the note's release. weight_intonation defaults to 0:
   intonation is reported with pitch but is not part of the overall score. */

typedef struct ns_practice_note_result {
  int32_t index;                 /* into the expected notes */
  int32_t final;
  int32_t pitch, timing, intonation, duration; /* verdict codes */
  int32_t raw_midi, detected_midi, context_corrected, intonation_frames;
  int64_t detected_id;
  double expected_hz, detected_hz, cents, cents_spread, confidence;
  double timing_error_ms, expected_duration_ms, detected_duration_ms, duration_error;
  double alignment_confidence;
  uint64_t revision;
  char reason[96];
} ns_practice_note_result;

typedef struct ns_practice_extra_note {
  int64_t detected_id;
  int32_t midi, measure, during_rest, final;
  double onset_quarters, onset_ms, duration_ms, confidence;
} ns_practice_extra_note;

typedef struct ns_practice_state {
  int32_t active;                /* started and not stopped */
  int32_t attached;              /* to a live pitch detector */
  int32_t clock_state;           /* 0 stopped, 1 count-in, 2 running, 3 paused */
  int32_t current_index;         /* expected note at the playing position, -1 */
  int32_t expected_notes, result_count, extra_count;
  int32_t ignored_detections;    /* metronome clicks */
  uint64_t revision;
  double position_quarters;      /* score position at the latest update; NaN unknown */
  double now_ms;                 /* session time of the latest update */
  int64_t frames, notes, updates;
  double update_ms_last, update_ms_p95, update_ms_max;    /* evaluator cost */
  double feedback_latency_ms_p50, feedback_latency_ms_p95; /* detected onset → first verdict */
} ns_practice_state;

NS_API void ns_practice_default_config(ns_practice_config* out);
NS_API ns_practice* ns_practice_create(void);
/* Detaches and releases the session. */
NS_API void ns_practice_destroy(ns_practice* practice);
/* Expected notes (sorted by onset) and measures (sorted by start); only while
   inactive. */
NS_API ns_status ns_practice_set_score(ns_practice* practice, const ns_practice_expected_note* notes, int32_t note_count,
                                       const ns_practice_measure* measures, int32_t measure_count);
NS_API ns_status ns_practice_configure(ns_practice* practice, const ns_practice_config* config);
NS_API ns_status ns_practice_get_config(ns_practice* practice, ns_practice_config* out);
/* Detector (required) and metronome (optional, may be NULL). Only while
   inactive. The handles must outlive the attachment or be destroyed through
   their own API (which detaches them safely). */
NS_API ns_status ns_practice_attach(ns_practice* practice, ns_pitch_detector* detector, ns_metronome* metronome);
NS_API void ns_practice_detach(ns_practice* practice);
/* Starts a new evaluation (previous results are discarded). */
NS_API ns_status ns_practice_start(ns_practice* practice);
/* Ends the evaluation: open results become final; results stay readable. */
NS_API ns_status ns_practice_stop(ns_practice* practice);
/* A clock sample without a metronome: session time (ms), score position
   (quarters) and clock state (see ns_practice_state.clock_state). */
NS_API ns_status ns_practice_submit_clock(ns_practice* practice, double time_ms, double quarters, int32_t clock_state);
/* Re-evaluates at the latest time (also done on every detector batch). With
   a metronome attached the evaluation follows the session clock: call it
   regularly (the app polls every 25 ms) so the score position, the current
   note and the verdicts advance even when the microphone delivers late or
   nothing; audio missing beyond the delivery grace (250-1500 ms, from the
   measured lag) is treated as signal loss (notes there become uncertain,
   "microphone signal lost"), never as an indefinite wait. Without a
   metronome (submitted clock), time follows the submitted data only. */
NS_API ns_status ns_practice_update(ns_practice* practice);
NS_API ns_status ns_practice_get_state(ns_practice* practice, ns_practice_state* out);
/* Results whose revision is greater than `after_revision`, in score order;
   returns the count written (at most capacity), -1 on error. */
NS_API int32_t ns_practice_read_results(ns_practice* practice, uint64_t after_revision, ns_practice_note_result* out,
                                        int32_t capacity);
NS_API int32_t ns_practice_read_extras(ns_practice* practice, ns_practice_extra_note* out, int32_t capacity);
/* Summary (scores, metrics, coverage, measures) as JSON; caller frees. */
NS_API char* ns_practice_summary_json(ns_practice* practice);
/* The verdict codes and their keys as JSON; caller frees. */
NS_API char* ns_practice_verdict_keys_json(void);

#ifdef __cplusplus
}
#endif

#endif /* NAVASYNC_C_H */
