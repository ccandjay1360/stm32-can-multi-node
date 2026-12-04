#include "ui_home.h"
#include "bsp_uart1.h"
#include "can_proto.h"
#include "history_view.h"
#include "lvgl.h"

#define UI_BG 0xEDF2F5
#define UI_SURFACE 0xFFFFFF
#define UI_TEXT 0x182B3A
#define UI_MUTED 0x526675
#define UI_TEMP 0xAC490C
#define UI_HUMI 0x126AAB
#define UI_TRACK 0xDFE8EF
#define UI_ON_BG 0xDCEFE2
#define UI_ON_TEXT 0x21643B
#define UI_OFF_BG 0xDFE5EB

#define HISTORY_CHART_POINTS 8U
#define HISTORY_LIST_ROWS 4U
#define ENV_STALE_MS 9000U
#define IMU_STALE_MS 3000U

typedef enum
{
    UI_PAGE_ENV,
    UI_PAGE_IMU,
    UI_PAGE_HISTORY,
    UI_PAGE_INFO,
    UI_PAGE_COUNT
} ui_page_t;

typedef enum
{
    SAMPLE_OFFLINE,
    SAMPLE_FAULT,
    SAMPLE_WAITING,
    SAMPLE_LIVE,
    SAMPLE_STALE
} sample_status_t;

typedef struct
{
    lv_obj_t *online_label;
    lv_obj_t *sample_label;
    sample_status_t sample_status;
    uint32_t age_s;
} live_labels_t;

static lv_obj_t *root;
static lv_obj_t *pages[UI_PAGE_COUNT];
static lv_obj_t *nav_buttons[UI_PAGE_COUNT];
static live_labels_t env_labels;
static live_labels_t imu_labels;
static lv_obj_t *temp_label;
static lv_obj_t *humi_label;
static lv_obj_t *humi_bar;
static lv_obj_t *accel_labels[3];
static lv_obj_t *gyro_labels[3];
static lv_obj_t *history_sections[2];
static lv_obj_t *history_tabs[2];
static lv_obj_t *imu_history_status;
static lv_obj_t *imu_history_init_button;
static lv_obj_t *imu_history_rows[IMU_HISTORY_CAPACITY];
static lv_obj_t *info_online_label;
static lv_obj_t *info_uptime_label;
static lv_obj_t *history_state_label;
static lv_obj_t *history_init_button;
static lv_obj_t *history_temp_chart;
static lv_obj_t *history_humi_chart;
static lv_obj_t *history_rows[HISTORY_LIST_ROWS];
static lv_chart_series_t *history_temp_series;
static lv_chart_series_t *history_humi_series;
static lv_style_t card_style;

static node_info_t last_node[2];
static bool has_rendered;
static history_view_request_t history_pending_request;
static ui_page_t current_page;
static uint8_t history_selection;
static uint16_t displayed_imu_count = UINT16_MAX;
static uint32_t displayed_imu_seq;
static bool displayed_imu_can_format;
static uint32_t displayed_uptime_s = UINT32_MAX;
static uint32_t previous_tick;
static uint32_t uptime_s;
static uint32_t uptime_remainder_ms;

static lv_obj_t *Create_Label(lv_obj_t *parent, const char *text,
                              const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

static void Configure_Container(lv_obj_t *obj)
{
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
}

static lv_obj_t *Create_Button(lv_obj_t *parent, const char *text, bool selected)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, 64, 36);
    lv_obj_set_style_radius(button, 8, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(selected ? UI_TEXT : UI_TRACK), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x34546A), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_t *label = Create_Label(button, text, &lv_font_montserrat_12,
                                   selected ? UI_SURFACE : UI_TEXT);
    lv_obj_center(label);
    return button;
}

static void Set_Page(ui_page_t page);

static void Nav_Button_Click(lv_event_t *event)
{
    lv_obj_t *button = lv_event_get_target(event);
    for (ui_page_t page = UI_PAGE_ENV; page < UI_PAGE_COUNT; page++)
    {
        if (button == nav_buttons[page])
        {
            Set_Page(page);
            return;
        }
    }
}

static void History_Initialize_Cancel(lv_event_t *event)
{
    lv_msgbox_close_async((lv_obj_t *)lv_event_get_user_data(event));
}

static void History_Initialize_Confirm(lv_event_t *event)
{
    lv_obj_t *dialog = lv_event_get_user_data(event);
    lv_obj_t *button = lv_obj_get_user_data(dialog);
    bool is_imu = button == imu_history_init_button;
    lv_obj_t *status = is_imu ? imu_history_status : history_state_label;
    if (is_imu ? History_View_FormatImu() : History_View_Format())
    {
        history_pending_request = is_imu ? HISTORY_VIEW_REQUEST_FORMAT_IMU : HISTORY_VIEW_REQUEST_FORMAT;
        lv_obj_add_state(button, LV_STATE_DISABLED);
        lv_label_set_text(status, is_imu ? "Initializing IMU history..." : "Initializing history...");
    }
    else
    {
        lv_label_set_text(status, "History busy. Please try again.");
    }
    lv_msgbox_close_async(dialog);
}

static void History_Initialize_Click(lv_event_t *event)
{
    if (history_pending_request == HISTORY_VIEW_REQUEST_FORMAT ||
        history_pending_request == HISTORY_VIEW_REQUEST_FORMAT_IMU)
    {
        return;
    }
    lv_obj_t *button = lv_event_get_target(event);
    bool is_imu = button == imu_history_init_button;
    lv_obj_t *dialog = lv_msgbox_create(NULL);
    lv_obj_set_user_data(dialog, button);
    lv_obj_set_width(dialog, 284);
    lv_obj_set_style_radius(dialog, 0, LV_PART_MAIN);
    lv_obj_set_style_text_font(dialog, &lv_font_montserrat_14, 0);
    lv_msgbox_add_title(dialog, is_imu ? "Initialize IMU history?" : "Initialize history?");
    lv_msgbox_add_text(dialog,
                       is_imu ? "Erase all saved IMU records and start a new log? "
                                "Temperature/humidity records are kept." :
                       "Clear the history area and start a new log? "
                       "Existing data in this area will be erased. "
                       "Other Flash areas are kept.");
    lv_obj_t *cancel = lv_msgbox_add_footer_button(dialog, "Cancel");
    lv_obj_add_event_cb(cancel, History_Initialize_Cancel, LV_EVENT_CLICKED, dialog);
    lv_obj_t *confirm = lv_msgbox_add_footer_button(dialog, is_imu ? "Erase IMU log" : "Erase history");
    lv_obj_set_style_bg_color(confirm, lv_color_hex(UI_TEMP), 0);
    lv_obj_add_event_cb(confirm, History_Initialize_Confirm, LV_EVENT_CLICKED, dialog);
    lv_obj_center(dialog);
}

static void Refresh_Nav_Styles(void)
{
    for (ui_page_t page = UI_PAGE_ENV; page < UI_PAGE_COUNT; page++)
    {
        bool selected = page == current_page;
        lv_obj_set_style_bg_color(nav_buttons[page], lv_color_hex(selected ? UI_TEXT : UI_TRACK), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(nav_buttons[page], 0),
                                    lv_color_hex(selected ? UI_SURFACE : UI_TEXT), 0);
    }
}

static void Request_History(void)
{
    if (history_pending_request != HISTORY_VIEW_REQUEST_NONE)
    {
        return;
    }
    if (history_selection == 0U)
    {
        if (History_View_Request())
        {
            history_pending_request = HISTORY_VIEW_REQUEST_READ;
        }
        else
        {
            lv_label_set_text(history_state_label, "History request busy");
        }
    }
    else if (History_View_RequestImu())
    {
        history_pending_request = HISTORY_VIEW_REQUEST_READ_IMU;
    }
    else
    {
        lv_label_set_text(imu_history_status, "History request busy");
        displayed_imu_count = UINT16_MAX;
    }
}

static void History_Tab_Click(lv_event_t *event)
{
    uint8_t selection = lv_event_get_target(event) == history_tabs[0] ? 0U : 1U;
    if (selection == history_selection)
    {
        return;
    }
    lv_obj_add_flag(history_sections[history_selection], LV_OBJ_FLAG_HIDDEN);
    history_selection = selection;
    lv_obj_remove_flag(history_sections[selection], LV_OBJ_FLAG_HIDDEN);
    for (uint8_t tab = 0; tab < 2U; tab++)
    {
        bool selected = tab == selection;
        lv_obj_set_style_bg_color(history_tabs[tab], lv_color_hex(selected ? UI_TEXT : UI_TRACK), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(history_tabs[tab], 0),
                                    lv_color_hex(selected ? UI_SURFACE : UI_TEXT), 0);
    }
    Request_History();
}

static void Set_Page(ui_page_t page)
{
    if (page == current_page)
    {
        return;
    }
    lv_obj_add_flag(pages[current_page], LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(pages[page], LV_OBJ_FLAG_HIDDEN);
    current_page = page;
    if (page == UI_PAGE_HISTORY)
    {
        Printf("ui HISTORY clicked");
        Request_History();
    }
    Refresh_Nav_Styles();
}

static lv_obj_t *Create_Page(ui_page_t page, uint32_t gap)
{
    lv_obj_t *view = lv_obj_create(root);
    Configure_Container(view);
    lv_obj_set_size(view, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_grow(view, 1);
    lv_obj_set_flex_flow(view, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(view, 4, 0);
    lv_obj_set_style_pad_row(view, gap, 0);
    if (page != current_page)
    {
        lv_obj_add_flag(view, LV_OBJ_FLAG_HIDDEN);
    }
    pages[page] = view;
    return view;
}

static void Create_Live_Header(lv_obj_t *page, const char *title, live_labels_t *labels)
{
    lv_obj_t *header = lv_obj_create(page);
    Configure_Container(header);
    lv_obj_set_size(header, LV_PCT(100), 36);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Create_Label(header, title, &lv_font_montserrat_12, UI_MUTED);
    labels->online_label = Create_Label(header, "OFFLINE", &lv_font_montserrat_12, UI_MUTED);
    lv_obj_set_style_bg_opa(labels->online_label, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(labels->online_label, lv_color_hex(UI_OFF_BG), 0);
    lv_obj_set_style_radius(labels->online_label, 8, 0);
    lv_obj_set_style_pad_hor(labels->online_label, 9, 0);
    lv_obj_set_style_pad_ver(labels->online_label, 6, 0);
    labels->sample_label = Create_Label(page, "No heartbeat", &lv_font_montserrat_12, UI_MUTED);
}

static void Create_Axis_Group(lv_obj_t *page, const char *title, lv_obj_t *labels[3])
{
    static const char *const axis_names[] = {"X", "Y", "Z"};
    lv_obj_t *group = lv_obj_create(page);
    Configure_Container(group);
    lv_obj_add_style(group, &card_style, 0);
    lv_obj_set_size(group, LV_PCT(100), 120);
    lv_obj_set_flex_grow(group, 1);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(group, LV_FLEX_ALIGN_SPACE_AROUND,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    Create_Label(group, title, &lv_font_montserrat_12, UI_MUTED);

    lv_obj_t *row = lv_obj_create(group);
    Configure_Container(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    for (uint32_t axis = 0; axis < 3U; axis++)
    {
        lv_obj_t *column = lv_obj_create(row);
        Configure_Container(column);
        lv_obj_set_size(column, 0, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(column, 1);
        lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(column, 6, 0);
        Create_Label(column, axis_names[axis], &lv_font_montserrat_12, UI_MUTED);
        labels[axis] = Create_Label(column, "--", &lv_font_montserrat_20, UI_TEXT);
    }
}

static lv_obj_t *Create_Card(lv_obj_t *parent, const char *title,
                             uint32_t accent, const char *unit,
                             lv_obj_t **value_label)
{
    lv_obj_t *card = lv_obj_create(parent);
    Configure_Container(card);
    lv_obj_add_style(card, &card_style, 0);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, 150);
    lv_obj_set_flex_grow(card, 1);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_AROUND,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_border_width(card, 3, 0);
    lv_obj_set_style_border_side(card, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(accent), 0);
    Create_Label(card, title, &lv_font_montserrat_12, accent);

    lv_obj_t *value_row = lv_obj_create(card);
    Configure_Container(value_row);
    lv_obj_set_size(value_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(value_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(value_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(value_row, 8, 0);
    *value_label = Create_Label(value_row, "--.-", &lv_font_montserrat_48, UI_TEXT);
    lv_obj_t *unit_label = Create_Label(value_row, unit, &lv_font_montserrat_20, UI_MUTED);
    lv_obj_set_style_pad_bottom(unit_label, 7, 0);
    return card;
}

static lv_obj_t *Create_History_Chart(lv_obj_t *parent, const char *title,
                                      uint32_t color, int32_t min, int32_t max,
                                      lv_obj_t **chart_out,
                                      lv_chart_series_t **series_out)
{
    lv_obj_t *card = lv_obj_create(parent);
    Configure_Container(card);
    lv_obj_add_style(card, &card_style, 0);
    lv_obj_set_width(card, LV_PCT(100));
    lv_obj_set_height(card, 85);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(card, 8, 0);
    lv_obj_set_style_pad_row(card, 2, 0);
    Create_Label(card, title, &lv_font_montserrat_12, color);

    *chart_out = lv_chart_create(card);
    lv_obj_set_size(*chart_out, LV_PCT(100), 54);
    lv_chart_set_type(*chart_out, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(*chart_out, HISTORY_CHART_POINTS);
    lv_chart_set_axis_range(*chart_out, LV_CHART_AXIS_PRIMARY_Y, min, max);
    lv_chart_set_div_line_count(*chart_out, 3, 4);
    lv_obj_set_style_bg_opa(*chart_out, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_line_color(*chart_out, lv_color_hex(UI_TRACK), LV_PART_MAIN);
    lv_obj_set_style_line_width(*chart_out, 1, LV_PART_MAIN);
    *series_out = lv_chart_add_series(*chart_out, lv_color_hex(color), LV_CHART_AXIS_PRIMARY_Y);
    return card;
}

static void Render_History(const history_view_t *view)
{
    if (!view->ready)
    {
        lv_label_set_text(history_state_label,
                          view->request == HISTORY_VIEW_REQUEST_FORMAT ? "Initialization failed. Check serial log." : "Flash history unavailable");
        lv_obj_remove_flag(history_init_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_state(history_init_button, LV_STATE_DISABLED);
        return;
    }
    lv_obj_add_flag(history_init_button, LV_OBJ_FLAG_HIDDEN);

    if (view->count == 0U)
    {
        lv_label_set_text(history_state_label, "No saved samples yet");
    }
    else
    {
        lv_label_set_text_fmt(history_state_label, "Latest %u saved samples",
                              (unsigned)view->count);
    }

    int32_t temp_values[HISTORY_CHART_POINTS];
    int32_t humi_values[HISTORY_CHART_POINTS];
    for (uint32_t i = 0; i < HISTORY_CHART_POINTS; i++)
    {
        temp_values[i] = LV_CHART_POINT_NONE;
        humi_values[i] = LV_CHART_POINT_NONE;
    }

    /* Storage returns newest-first; charts read left-to-right from oldest to newest. */
    for (uint32_t i = 0; i < view->count && i < HISTORY_CHART_POINTS; i++)
    {
        uint32_t dst = HISTORY_CHART_POINTS - view->count + i;
        uint32_t src = view->count - 1U - i;
        temp_values[dst] = view->records.env[src].sample.temp;
        humi_values[dst] = view->records.env[src].sample.humi;
    }
    lv_chart_set_series_values(history_temp_chart, history_temp_series,
                               temp_values, HISTORY_CHART_POINTS);
    lv_chart_set_series_values(history_humi_chart, history_humi_series,
                               humi_values, HISTORY_CHART_POINTS);
    lv_chart_refresh(history_temp_chart);
    lv_chart_refresh(history_humi_chart);

    for (uint32_t i = 0; i < HISTORY_LIST_ROWS; i++)
    {
        if (i < view->count)
        {
            const history_record_t *record = &view->records.env[i];
            int32_t temp = record->sample.temp;
            int32_t magnitude = temp < 0 ? -temp : temp;
            lv_label_set_text_fmt(history_rows[i],
                                  "#%lu   %s%ld.%ld C   %u.%u %%",
                                  (unsigned long)record->record_seq,
                                  temp < 0 ? "-" : "",
                                  (long)(magnitude / 10), (long)(magnitude % 10),
                                  (unsigned)(record->sample.humi / 10U),
                                  (unsigned)(record->sample.humi % 10U));
        }
        else
        {
            lv_label_set_text(history_rows[i], "");
        }
    }
}

static void Render_Imu_History(const history_view_t *view)
{
    uint16_t count = view->ready ? view->count : 0U;
    uint32_t newest = count != 0U ? view->records.imu[0].record_seq : 0U;
    uint16_t state_count = view->ready ? count : UINT16_MAX - 1U;
    bool formatted = view->request == HISTORY_VIEW_REQUEST_FORMAT_IMU;
    if (!formatted && state_count == displayed_imu_count && newest == displayed_imu_seq &&
        view->can_format_imu == displayed_imu_can_format)
    {
        return;
    }
    displayed_imu_count = state_count;
    displayed_imu_seq = newest;
    displayed_imu_can_format = view->can_format_imu;
    if (view->can_format_imu)
    {
        lv_obj_remove_flag(imu_history_init_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_state(imu_history_init_button, LV_STATE_DISABLED);
    }
    else
    {
        lv_obj_add_flag(imu_history_init_button, LV_OBJ_FLAG_HIDDEN);
    }
    if (!view->ready)
    {
        lv_label_set_text(imu_history_status, formatted ? "IMU initialization failed. Check serial log." : "IMU storage unavailable");
    }
    else if (count == 0U)
    {
        lv_label_set_text(imu_history_status, "Waiting for saved IMU samples");
    }
    else
    {
        lv_label_set_text_fmt(imu_history_status, "Latest %u IMU records / raw counts", (unsigned)count);
    }

    for (uint16_t index = 0; index < IMU_HISTORY_CAPACITY; index++)
    {
        lv_obj_t *row = imu_history_rows[index];
        if (index >= count)
        {
            lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const imu_history_record_t *record = &view->records.imu[index];
        lv_label_set_text_fmt(row, "Record %lu / Sample %u\nA: %d, %d, %d\nG: %d, %d, %d",
                              (unsigned long)record->record_seq, (unsigned)record->sample_seq,
                              (int)record->accel[0], (int)record->accel[1], (int)record->accel[2],
                              (int)record->gyro[0], (int)record->gyro[1], (int)record->gyro[2]);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *Create_History_Section(lv_obj_t *parent)
{
    lv_obj_t *section = lv_obj_create(parent);
    Configure_Container(section);
    lv_obj_set_size(section, LV_PCT(100), 0);
    lv_obj_set_flex_grow(section, 1);
    lv_obj_set_flex_flow(section, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(section, 6, 0);
    return section;
}

static void Create_Info_Page(void)
{
    lv_obj_t *page = Create_Page(UI_PAGE_INFO, 10);
    Create_Label(page, "Gateway information", &lv_font_montserrat_20, UI_TEXT);
    lv_obj_t *details = lv_obj_create(page);
    Configure_Container(details);
    lv_obj_add_style(details, &card_style, 0);
    lv_obj_set_size(details, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(details, LV_FLEX_FLOW_COLUMN);
    Create_Label(details, "MODEL", &lv_font_montserrat_12, UI_MUTED);
    Create_Label(details, "STM32F407ZGT6", &lv_font_montserrat_20, UI_TEXT);
    Create_Label(details, "CAN BUS", &lv_font_montserrat_12, UI_MUTED);
    Create_Label(details, "500 kbit/s / Standard ID", &lv_font_montserrat_14, UI_TEXT);
    Create_Label(details, "PROTOCOL", &lv_font_montserrat_12, UI_MUTED);
    Create_Label(details, "Multi-node V2", &lv_font_montserrat_14, UI_TEXT);
    Create_Label(details, "ONLINE NODES", &lv_font_montserrat_12, UI_MUTED);
    info_online_label = Create_Label(details, "0 / 2", &lv_font_montserrat_20, UI_TEXT);
    Create_Label(details, "UPTIME", &lv_font_montserrat_12, UI_MUTED);
    info_uptime_label = Create_Label(details, "00:00:00", &lv_font_montserrat_20, UI_TEXT);
}

void UI_Home_Create(void)
{
    if (root != NULL)
    {
        return;
    }

    lv_style_init(&card_style);
    lv_style_set_bg_color(&card_style, lv_color_hex(UI_SURFACE));
    lv_style_set_bg_opa(&card_style, LV_OPA_COVER);
    lv_style_set_radius(&card_style, 12);
    lv_style_set_pad_all(&card_style, 14);
    lv_style_set_pad_row(&card_style, 8);

    root = lv_obj_create(lv_screen_active());
    Configure_Container(root);
    lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(root, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(root, 12, 0);
    lv_obj_set_style_pad_row(root, 8, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);

    static const char *const nav_names[] = {"TEMP / RH", "MPU6050", "HISTORY", "INFO"};
    lv_obj_t *nav = lv_obj_create(root);
    Configure_Container(nav);
    lv_obj_set_size(nav, LV_PCT(100), 44);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(nav, 8, 0);
    for (ui_page_t page = UI_PAGE_ENV; page < UI_PAGE_COUNT; page++)
    {
        nav_buttons[page] = Create_Button(nav, nav_names[page], page == current_page);
        lv_obj_set_height(nav_buttons[page], LV_PCT(100));
        lv_obj_set_flex_grow(nav_buttons[page], 1);
        lv_obj_add_event_cb(nav_buttons[page], Nav_Button_Click, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *env_page = Create_Page(UI_PAGE_ENV, 10);
    Create_Live_Header(env_page, "NODE 01 / TEMPERATURE & RH", &env_labels);
    Create_Card(env_page, "TEMPERATURE", UI_TEMP, "C", &temp_label);
    lv_obj_t *humi_card = Create_Card(env_page, "HUMIDITY", UI_HUMI, "% RH", &humi_label);
    humi_bar = lv_bar_create(humi_card);
    lv_obj_set_size(humi_bar, LV_PCT(100), 10);
    lv_bar_set_range(humi_bar, 0, 1000);
    lv_bar_set_value(humi_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(humi_bar, lv_color_hex(UI_TRACK), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(humi_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(humi_bar, lv_color_hex(UI_HUMI), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(humi_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(humi_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(humi_bar, 5, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(humi_bar, 300, 0);

    lv_obj_t *imu_page = Create_Page(UI_PAGE_IMU, 10);
    Create_Live_Header(imu_page, "NODE 02 / MPU6050", &imu_labels);
    Create_Axis_Group(imu_page, "ACCELERATION / RAW COUNTS", accel_labels);
    Create_Axis_Group(imu_page, "ANGULAR RATE / RAW COUNTS", gyro_labels);

    lv_obj_t *history = Create_Page(UI_PAGE_HISTORY, 6);
    lv_obj_t *selector = lv_obj_create(history);
    Configure_Container(selector);
    lv_obj_set_size(selector, LV_PCT(100), 44);
    lv_obj_set_flex_flow(selector, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(selector, 8, 0);
    history_tabs[0] = Create_Button(selector, "TEMP LOG", true);
    history_tabs[1] = Create_Button(selector, "IMU LOG", false);
    for (uint8_t tab = 0; tab < 2U; tab++)
    {
        lv_obj_set_height(history_tabs[tab], LV_PCT(100));
        lv_obj_set_flex_grow(history_tabs[tab], 1);
        lv_obj_add_event_cb(history_tabs[tab], History_Tab_Click, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *history_page = Create_History_Section(history);
    history_sections[0] = history_page;

    history_state_label = Create_Label(history_page, "Open HISTORY to load saved samples",
                                       &lv_font_montserrat_12, UI_MUTED);
    lv_obj_set_width(history_state_label, LV_PCT(100));

    history_init_button = Create_Button(history_page, "Initialize history", false);
    lv_obj_set_width(history_init_button, 164);
    lv_obj_add_flag(history_init_button, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(history_init_button, History_Initialize_Click, LV_EVENT_CLICKED, NULL);

    Create_History_Chart(history_page, "TEMPERATURE  /  UNITS: 0.1 C",
                         UI_TEMP, -400, 800, &history_temp_chart, &history_temp_series);
    Create_History_Chart(history_page, "HUMIDITY  /  UNITS: 0.1%",
                         UI_HUMI, 0, 1000, &history_humi_chart, &history_humi_series);

    lv_obj_t *list_card = lv_obj_create(history_page);
    Configure_Container(list_card);
    lv_obj_add_style(list_card, &card_style, 0);
    lv_obj_set_size(list_card, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(list_card, 1);
    lv_obj_set_flex_flow(list_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(list_card, 8, 0);
    lv_obj_set_style_pad_row(list_card, 3, 0);
    Create_Label(list_card, "NODE 01 / SAVED RECORDS", &lv_font_montserrat_12, UI_TEXT);
    for (uint32_t i = 0; i < HISTORY_LIST_ROWS; i++)
    {
        history_rows[i] = Create_Label(list_card, "", &lv_font_montserrat_12, UI_MUTED);
        lv_obj_set_width(history_rows[i], LV_PCT(100));
    }

    lv_obj_t *imu_history_page = Create_History_Section(history);
    history_sections[1] = imu_history_page;
    lv_obj_add_flag(imu_history_page, LV_OBJ_FLAG_HIDDEN);
    imu_history_status = Create_Label(imu_history_page, "Loading IMU records...", &lv_font_montserrat_12, UI_MUTED);
    lv_obj_set_width(imu_history_status, LV_PCT(100));
    imu_history_init_button = Create_Button(imu_history_page, "Initialize IMU history", false);
    lv_obj_set_width(imu_history_init_button, 176);
    lv_obj_add_flag(imu_history_init_button, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(imu_history_init_button, History_Initialize_Click, LV_EVENT_CLICKED, NULL);
    for (uint16_t index = 0; index < IMU_HISTORY_CAPACITY; index++)
    {
        lv_obj_t *row = Create_Label(imu_history_page, "", &lv_font_montserrat_12, UI_TEXT);
        lv_obj_add_style(row, &card_style, 0);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_style_pad_all(row, 8, 0);
        lv_obj_set_style_text_line_space(row, 3, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
        imu_history_rows[index] = row;
    }
    Create_Info_Page();
    Refresh_Nav_Styles();
}

static bool Can_Show_Sample(const node_info_t *node)
{
    return node->online && !node->sensor_fault && node->has_measurement;
}

static void Update_Live_Header(live_labels_t *labels, const node_info_t *node,
                               const node_info_t *previous, uint32_t now_ms, uint32_t stale_ms)
{
    if (!has_rendered || node->online != previous->online)
    {
        lv_label_set_text(labels->online_label, node->online ? "ONLINE" : "OFFLINE");
        lv_obj_set_style_bg_color(labels->online_label,
                                  lv_color_hex(node->online ? UI_ON_BG : UI_OFF_BG), 0);
        lv_obj_set_style_text_color(labels->online_label,
                                    lv_color_hex(node->online ? UI_ON_TEXT : UI_MUTED), 0);
    }

    uint32_t age_ms = now_ms - node->last_measurement_rx_ms;
    uint32_t age_s = 0U;
    sample_status_t status = SAMPLE_OFFLINE;
    if (node->online)
    {
        if (node->sensor_fault)
        {
            status = SAMPLE_FAULT;
        }
        else if (!node->has_measurement)
        {
            status = SAMPLE_WAITING;
        }
        else
        {
            status = age_ms >= stale_ms ? SAMPLE_STALE : SAMPLE_LIVE;
            age_s = age_ms / 1000U;
        }
    }

    if (has_rendered && status == labels->sample_status && age_s == labels->age_s &&
        ((status != SAMPLE_LIVE && status != SAMPLE_STALE) ||
         node->last_sample_seq == previous->last_sample_seq))
    {
        return;
    }

    if (status == SAMPLE_LIVE || status == SAMPLE_STALE)
    {
        lv_label_set_text_fmt(labels->sample_label, "%s #%u / %lu s ago",
                              status == SAMPLE_STALE ? "Stale sample" : "Sample",
                              (unsigned)node->last_sample_seq, (unsigned long)age_s);
    }
    else
    {
        static const char *const messages[] = {"No heartbeat", "Sensor fault", "Waiting for measurement"};
        lv_label_set_text(labels->sample_label, messages[status]);
    }
    lv_obj_set_style_text_color(labels->sample_label,
                                lv_color_hex(status == SAMPLE_FAULT || status == SAMPLE_STALE ? UI_TEMP : UI_MUTED), 0);
    labels->sample_status = status;
    labels->age_s = age_s;
}

static void Update_Environment(const node_info_t *node, const node_info_t *previous)
{
    bool was_visible = has_rendered && Can_Show_Sample(previous);
    if (!Can_Show_Sample(node))
    {
        if (was_visible)
        {
            lv_label_set_text(temp_label, "--.-");
            lv_label_set_text(humi_label, "--.-");
            lv_bar_set_value(humi_bar, 0, LV_ANIM_OFF);
        }
        return;
    }

    if (!was_visible || node->sample.env.temp != previous->sample.env.temp)
    {
        int32_t temp = node->sample.env.temp;
        int32_t magnitude = temp < 0 ? -temp : temp;
        lv_label_set_text_fmt(temp_label, "%s%ld.%ld", temp < 0 ? "-" : "",
                              (long)(magnitude / 10), (long)(magnitude % 10));
    }
    if (!was_visible || node->sample.env.humi != previous->sample.env.humi)
    {
        uint16_t humi = node->sample.env.humi;
        lv_label_set_text_fmt(humi_label, "%u.%u", (unsigned)(humi / 10U), (unsigned)(humi % 10U));
        lv_bar_set_value(humi_bar, humi, was_visible ? LV_ANIM_ON : LV_ANIM_OFF);
    }
}

static void Update_Axes(lv_obj_t *labels[3], const int16_t values[3], const int16_t previous[3],
                        bool visible, bool was_visible)
{
    for (uint32_t axis = 0; axis < 3U; axis++)
    {
        if (visible && (!was_visible || values[axis] != previous[axis]))
        {
            lv_label_set_text_fmt(labels[axis], "%d", (int)values[axis]);
        }
        else if (!visible && was_visible)
        {
            lv_label_set_text(labels[axis], "--");
        }
    }
}

void UI_Home_Update(void)
{
    if (root == NULL)
    {
        return;
    }

    history_view_t view;
    if (History_View_Poll(&view))
    {
        /* A read already in flight may finish after initialization was queued.
         * Only the format result can finish an outstanding format request. */
        if (view.request == history_pending_request)
        {
            history_pending_request = HISTORY_VIEW_REQUEST_NONE;
            if (view.request == HISTORY_VIEW_REQUEST_READ_IMU || view.request == HISTORY_VIEW_REQUEST_FORMAT_IMU)
            {
                Render_Imu_History(&view);
            }
            else
            {
                Render_History(&view);
            }
        }
    }
    else if (current_page == UI_PAGE_HISTORY &&
             history_pending_request == HISTORY_VIEW_REQUEST_NONE &&
             lv_obj_has_flag(history_selection == 0U ? history_init_button : imu_history_init_button, LV_OBJ_FLAG_HIDDEN))
    {
        Request_History();
    }

    node_info_t node[2] = {0};
    Node_GetSnapshot(node);
    uint32_t now_ms = HAL_GetTick();
    uint32_t elapsed_ms = now_ms - previous_tick;
    previous_tick = now_ms;
    uptime_s += elapsed_ms / 1000U;
    uptime_remainder_ms += elapsed_ms % 1000U;
    if (uptime_remainder_ms >= 1000U)
    {
        uptime_s++;
        uptime_remainder_ms -= 1000U;
    }
    if (current_page == UI_PAGE_INFO && uptime_s != displayed_uptime_s)
    {
        lv_label_set_text_fmt(info_uptime_label, "%02lu:%02lu:%02lu", (unsigned long)(uptime_s / 3600U),
                              (unsigned long)(uptime_s / 60U % 60U), (unsigned long)(uptime_s % 60U));
        lv_label_set_text_fmt(info_online_label, "%u / 2", (unsigned)((node[0].online != 0U) + (node[1].online != 0U)));
        displayed_uptime_s = uptime_s;
    }
    Update_Live_Header(&env_labels, &node[0], &last_node[0], now_ms, ENV_STALE_MS);
    Update_Live_Header(&imu_labels, &node[1], &last_node[1], now_ms, IMU_STALE_MS);
    Update_Environment(&node[0], &last_node[0]);

    bool imu_visible = Can_Show_Sample(&node[1]);
    bool imu_was_visible = has_rendered && Can_Show_Sample(&last_node[1]);
    Update_Axes(accel_labels, node[1].sample.imu.accel, last_node[1].sample.imu.accel,
                imu_visible, imu_was_visible);
    Update_Axes(gyro_labels, node[1].sample.imu.gyro, last_node[1].sample.imu.gyro,
                imu_visible, imu_was_visible);

    last_node[0] = node[0];
    last_node[1] = node[1];
    has_rendered = true;
}
