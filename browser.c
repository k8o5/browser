// gcc -o browser browser.c `pkg-config --cflags --libs gtk+-3.0 webkit2gtk-4.0` -O2
/*
 * ┌───┐ ┌───┐ ┌───┐
 * │K   │ │8  │ │5   │
 * └───┘ └───┘ └───┘
 */
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>
#include <string.h>
#include <stdlib.h>

#define HOME_PAGE "https://www.k8o5.github.io/search"

typedef struct {
    GtkWidget *window;
    GtkWidget *notebook;
    GtkWidget *url_entry;
    GtkWidget *status_bar;
    GtkWidget *progress_bar;
    GtkWidget *back_btn;
    GtkWidget *forward_btn;
    GtkWidget *refresh_btn;
    GtkWidget *stop_btn;
    GtkWidget *home_btn;
    GtkWidget *bookmarks_menu;
    GList *bookmarks;
    gboolean fullscreen;
    gboolean initialized;
} Browser;

typedef struct {
    Browser *browser;
    WebKitWebView *webview;
    GtkWidget *tab_label;
    GtkWidget *tab_box;
    GtkWidget *spinner;
    GtkWidget *close_btn;
} Tab;

static Browser *browser = NULL;

static gboolean is_valid_webview(WebKitWebView *webview) {
    return webview != NULL && WEBKIT_IS_WEB_VIEW(webview);
}

static WebKitWebView *get_current_webview(void) {
    if (!browser || !browser->notebook) return NULL;
    int page = gtk_notebook_get_current_page(GTK_NOTEBOOK(browser->notebook));
    if (page < 0) return NULL;
    GtkWidget *scrolled = gtk_notebook_get_nth_page(GTK_NOTEBOOK(browser->notebook), page);
    if (!scrolled || !GTK_IS_BIN(scrolled)) return NULL;
    GtkWidget *child = gtk_bin_get_child(GTK_BIN(scrolled));
    if (!child || !WEBKIT_IS_WEB_VIEW(child)) return NULL;
    return WEBKIT_WEB_VIEW(child);
}

static void update_nav_buttons(WebKitWebView *webview) {
    if (!browser->initialized) return;
    gboolean can_back = FALSE, can_forward = FALSE;
    if (is_valid_webview(webview)) {
        can_back = webkit_web_view_can_go_back(webview);
        can_forward = webkit_web_view_can_go_forward(webview);
    }
    gtk_widget_set_sensitive(browser->back_btn, can_back);
    gtk_widget_set_sensitive(browser->forward_btn, can_forward);
}

static void update_url_entry(WebKitWebView *webview) {
    if (!browser->initialized || !is_valid_webview(webview)) return;
    const gchar *uri = webkit_web_view_get_uri(webview);
    if (uri) gtk_entry_set_text(GTK_ENTRY(browser->url_entry), uri);
}

static void update_title(WebKitWebView *webview, Tab *tab) {
    if (!is_valid_webview(webview)) return;
    const gchar *title = webkit_web_view_get_title(webview);
    if (!title || !*title) title = webkit_web_view_get_uri(webview);
    if (!title) title = "New Tab";
    
    gchar *short_title = g_strndup(title, 20);
    gtk_label_set_text(GTK_LABEL(tab->tab_label), short_title);
    gtk_widget_set_tooltip_text(tab->tab_box, title);
    g_free(short_title);
    
    if (browser->initialized && webview == get_current_webview()) {
        gchar *win_title = g_strdup_printf("%s - Browser", title);
        gtk_window_set_title(GTK_WINDOW(browser->window), win_title);
        g_free(win_title);
    }
}

static void on_load_changed(WebKitWebView *webview, WebKitLoadEvent event, Tab *tab) {
    if (!is_valid_webview(webview)) return;
    switch (event) {
        case WEBKIT_LOAD_STARTED:
            gtk_spinner_start(GTK_SPINNER(tab->spinner));
            gtk_widget_show(browser->stop_btn);
            gtk_widget_hide(browser->refresh_btn);
            break;
        case WEBKIT_LOAD_COMMITTED:
            if (browser->initialized && webview == get_current_webview())
                update_url_entry(webview);
            break;
        case WEBKIT_LOAD_FINISHED:
            gtk_spinner_stop(GTK_SPINNER(tab->spinner));
            gtk_widget_hide(browser->stop_btn);
            gtk_widget_show(browser->refresh_btn);
            update_nav_buttons(webview);
            update_title(webview, tab);
            break;
        default: break;
    }
}

static void on_progress(WebKitWebView *webview, GParamSpec *pspec, gpointer data) {
    if (!is_valid_webview(webview)) return;
    if (browser->initialized && webview == get_current_webview()) {
        gdouble p = webkit_web_view_get_estimated_load_progress(webview);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(browser->progress_bar), p);
        if (p >= 1.0) gtk_widget_hide(browser->progress_bar);
        else gtk_widget_show(browser->progress_bar);
    }
}

static void on_title_changed(WebKitWebView *webview, GParamSpec *pspec, Tab *tab) {
    update_title(webview, tab);
}

static void on_hover_link(WebKitWebView *webview, WebKitHitTestResult *hit, guint mod, gpointer data) {
    const gchar *uri = webkit_hit_test_result_context_is_link(hit) 
        ? webkit_hit_test_result_get_link_uri(hit) : "";
    gtk_label_set_text(GTK_LABEL(browser->status_bar), uri);
}

static Tab *create_new_tab(const gchar *uri);

static WebKitWebView *on_create(WebKitWebView *webview, WebKitNavigationAction *action, gpointer data) {
    WebKitURIRequest *req = webkit_navigation_action_get_request(action);
    Tab *tab = create_new_tab(webkit_uri_request_get_uri(req));
    return tab->webview;
}

static void close_tab(GtkButton *btn, Tab *tab) {
    int pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->notebook));
    if (pages <= 1) { gtk_main_quit(); return; }
    
    for (int i = 0; i < pages; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(browser->notebook), i);
        GtkWidget *child = gtk_bin_get_child(GTK_BIN(page));
        if (WEBKIT_IS_WEB_VIEW(child) && WEBKIT_WEB_VIEW(child) == tab->webview) {
            gtk_notebook_remove_page(GTK_NOTEBOOK(browser->notebook), i);
            break;
        }
    }
    g_free(tab);
}

static Tab *create_new_tab(const gchar *uri) {
    Tab *tab = g_new0(Tab, 1);
    tab->browser = browser;
    
    tab->webview = WEBKIT_WEB_VIEW(webkit_web_view_new());
    
    WebKitSettings *s = webkit_web_view_get_settings(tab->webview);
    webkit_settings_set_enable_javascript(s, TRUE);
    webkit_settings_set_enable_webgl(s, TRUE);
    webkit_settings_set_javascript_can_open_windows_automatically(s, TRUE);
    webkit_settings_set_enable_developer_extras(s, TRUE);
    webkit_settings_set_hardware_acceleration_policy(s, WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
    
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scroll), GTK_WIDGET(tab->webview));
    
    tab->tab_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    tab->spinner = gtk_spinner_new();
    gtk_widget_set_size_request(tab->spinner, 16, 16);
    tab->tab_label = gtk_label_new("New Tab");
    gtk_label_set_width_chars(GTK_LABEL(tab->tab_label), 12);
    gtk_label_set_ellipsize(GTK_LABEL(tab->tab_label), PANGO_ELLIPSIZE_END);
    
    tab->close_btn = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);
    gtk_button_set_relief(GTK_BUTTON(tab->close_btn), GTK_RELIEF_NONE);
    
    gtk_box_pack_start(GTK_BOX(tab->tab_box), tab->spinner, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tab->tab_box), tab->tab_label, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(tab->tab_box), tab->close_btn, FALSE, FALSE, 0);
    gtk_widget_show_all(tab->tab_box);
    
    g_signal_connect(tab->close_btn, "clicked", G_CALLBACK(close_tab), tab);
    g_signal_connect(tab->webview, "load-changed", G_CALLBACK(on_load_changed), tab);
    g_signal_connect(tab->webview, "notify::estimated-load-progress", G_CALLBACK(on_progress), NULL);
    g_signal_connect(tab->webview, "notify::title", G_CALLBACK(on_title_changed), tab);
    g_signal_connect(tab->webview, "mouse-target-changed", G_CALLBACK(on_hover_link), NULL);
    g_signal_connect(tab->webview, "create", G_CALLBACK(on_create), NULL);
    
    gtk_widget_show_all(scroll);
    
    int n = gtk_notebook_append_page(GTK_NOTEBOOK(browser->notebook), scroll, tab->tab_box);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(browser->notebook), scroll, TRUE);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(browser->notebook), n);
    
    if (uri) webkit_web_view_load_uri(tab->webview, uri);
    return tab;
}

static void on_tab_switch(GtkNotebook *nb, GtkWidget *page, guint n, gpointer data) {
    if (!browser->initialized || !page || !GTK_IS_BIN(page)) return;
    GtkWidget *child = gtk_bin_get_child(GTK_BIN(page));
    if (!child || !WEBKIT_IS_WEB_VIEW(child)) return;
    WebKitWebView *wv = WEBKIT_WEB_VIEW(child);
    update_url_entry(wv);
    update_nav_buttons(wv);
}

static gchar *make_uri(const gchar *input) {
    if (g_str_has_prefix(input, "http://") || g_str_has_prefix(input, "https://") ||
        g_str_has_prefix(input, "file://")) return g_strdup(input);
    if (strchr(input, '.') && !strchr(input, ' '))
        return g_strdup_printf("https://%s", input);
    gchar *enc = g_uri_escape_string(input, NULL, TRUE);
    gchar *url = g_strdup_printf("https://www.google.com/search?q=%s", enc);
    g_free(enc);
    return url;
}

static void go_url(void) {
    const gchar *text = gtk_entry_get_text(GTK_ENTRY(browser->url_entry));
    if (!text || !*text) return;
    gchar *uri = make_uri(text);
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv)) webkit_web_view_load_uri(wv, uri);
    g_free(uri);
}

static void on_entry_activate(GtkEntry *e, gpointer d) { go_url(); }

static void on_back(GtkButton *b, gpointer d) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv) && webkit_web_view_can_go_back(wv))
        webkit_web_view_go_back(wv);
}

static void on_forward(GtkButton *b, gpointer d) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv) && webkit_web_view_can_go_forward(wv))
        webkit_web_view_go_forward(wv);
}

static void on_refresh(GtkButton *b, gpointer d) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv)) webkit_web_view_reload(wv);
}

static void on_stop(GtkButton *b, gpointer d) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv)) webkit_web_view_stop_loading(wv);
}

static void on_home(GtkButton *b, gpointer d) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv)) webkit_web_view_load_uri(wv, HOME_PAGE);
}

static void on_new_tab(GtkButton *b, gpointer d) { create_new_tab(HOME_PAGE); }

static void zoom_in(void) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv))
        webkit_web_view_set_zoom_level(wv, webkit_web_view_get_zoom_level(wv) + 0.1);
}

static void zoom_out(void) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv))
        webkit_web_view_set_zoom_level(wv, webkit_web_view_get_zoom_level(wv) - 0.1);
}

static void zoom_reset(void) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv)) webkit_web_view_set_zoom_level(wv, 1.0);
}

static void toggle_fullscreen(void) {
    if (browser->fullscreen) gtk_window_unfullscreen(GTK_WINDOW(browser->window));
    else gtk_window_fullscreen(GTK_WINDOW(browser->window));
    browser->fullscreen = !browser->fullscreen;
}

static void open_devtools(void) {
    WebKitWebView *wv = get_current_webview();
    if (is_valid_webview(wv))
        webkit_web_inspector_show(webkit_web_view_get_inspector(wv));
}

static void find_text(void) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Find", GTK_WINDOW(browser->window),
        GTK_DIALOG_MODAL, "_Find", GTK_RESPONSE_OK, "_Cancel", GTK_RESPONSE_CANCEL, NULL);
    GtkWidget *entry = gtk_entry_new();
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dlg))), entry);
    gtk_widget_show_all(dlg);
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        const gchar *txt = gtk_entry_get_text(GTK_ENTRY(entry));
        WebKitWebView *wv = get_current_webview();
        if (is_valid_webview(wv) && txt && *txt)
            webkit_find_controller_search(webkit_web_view_get_find_controller(wv), txt,
                WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND, 100);
    }
    gtk_widget_destroy(dlg);
}

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer d) {
    guint k = e->keyval;
    GdkModifierType m = e->state & gtk_accelerator_get_default_mod_mask();
    
    if (m == GDK_CONTROL_MASK) {
        switch (k) {
            case GDK_KEY_t: case GDK_KEY_T: create_new_tab(HOME_PAGE); return TRUE;
            case GDK_KEY_w: case GDK_KEY_W:
                if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(browser->notebook)) > 1)
                    gtk_notebook_remove_page(GTK_NOTEBOOK(browser->notebook),
                        gtk_notebook_get_current_page(GTK_NOTEBOOK(browser->notebook)));
                else gtk_main_quit();
                return TRUE;
            case GDK_KEY_l: case GDK_KEY_L:
                gtk_widget_grab_focus(browser->url_entry);
                gtk_editable_select_region(GTK_EDITABLE(browser->url_entry), 0, -1);
                return TRUE;
            case GDK_KEY_r: case GDK_KEY_R: on_refresh(NULL, NULL); return TRUE;
            case GDK_KEY_plus: case GDK_KEY_equal: zoom_in(); return TRUE;
            case GDK_KEY_minus: zoom_out(); return TRUE;
            case GDK_KEY_0: zoom_reset(); return TRUE;
            case GDK_KEY_f: case GDK_KEY_F: find_text(); return TRUE;
        }
    }
    if (k == GDK_KEY_F11) { toggle_fullscreen(); return TRUE; }
    if (k == GDK_KEY_F12) { open_devtools(); return TRUE; }
    if (k == GDK_KEY_F5) { on_refresh(NULL, NULL); return TRUE; }
    if (k == GDK_KEY_Escape) { on_stop(NULL, NULL); return TRUE; }
    if (m == GDK_MOD1_MASK) {
        if (k == GDK_KEY_Left) { on_back(NULL, NULL); return TRUE; }
        if (k == GDK_KEY_Right) { on_forward(NULL, NULL); return TRUE; }
    }
    return FALSE;
}

static GtkWidget *make_btn(const gchar *icon, const gchar *tip, GCallback cb) {
    GtkWidget *b = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_SMALL_TOOLBAR);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    if (cb) g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

static void build_ui(void) {
    browser = g_new0(Browser, 1);
    
    browser->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(browser->window), "Browser");
    gtk_window_set_default_size(GTK_WINDOW(browser->window), 1200, 800);
    g_signal_connect(browser->window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    g_signal_connect(browser->window, "key-press-event", G_CALLBACK(on_key), NULL);
    
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(browser->window), vbox);
    
    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_margin_start(toolbar, 4);
    gtk_widget_set_margin_end(toolbar, 4);
    gtk_widget_set_margin_top(toolbar, 4);
    gtk_widget_set_margin_bottom(toolbar, 4);
    
    browser->back_btn = make_btn("go-previous-symbolic", "Back", G_CALLBACK(on_back));
    browser->forward_btn = make_btn("go-next-symbolic", "Forward", G_CALLBACK(on_forward));
    browser->refresh_btn = make_btn("view-refresh-symbolic", "Refresh", G_CALLBACK(on_refresh));
    browser->stop_btn = make_btn("process-stop-symbolic", "Stop", G_CALLBACK(on_stop));
    browser->home_btn = make_btn("go-home-symbolic", "Home", G_CALLBACK(on_home));
    GtkWidget *new_btn = make_btn("tab-new-symbolic", "New Tab", G_CALLBACK(on_new_tab));
    
    gtk_widget_set_sensitive(browser->back_btn, FALSE);
    gtk_widget_set_sensitive(browser->forward_btn, FALSE);
    gtk_widget_set_no_show_all(browser->stop_btn, TRUE);
    
    browser->url_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(browser->url_entry), "Enter URL or search...");
    gtk_widget_set_hexpand(browser->url_entry, TRUE);
    g_signal_connect(browser->url_entry, "activate", G_CALLBACK(on_entry_activate), NULL);
    
    gtk_box_pack_start(GTK_BOX(toolbar), browser->back_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), browser->forward_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), browser->refresh_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), browser->stop_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), browser->home_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(toolbar), browser->url_entry, TRUE, TRUE, 4);
    gtk_box_pack_start(GTK_BOX(toolbar), new_btn, FALSE, FALSE, 0);
    
    gtk_box_pack_start(GTK_BOX(vbox), toolbar, FALSE, FALSE, 0);
    
    browser->progress_bar = gtk_progress_bar_new();
    gtk_widget_set_no_show_all(browser->progress_bar, TRUE);
    gtk_box_pack_start(GTK_BOX(vbox), browser->progress_bar, FALSE, FALSE, 0);
    
    browser->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(browser->notebook), TRUE);
    g_signal_connect(browser->notebook, "switch-page", G_CALLBACK(on_tab_switch), NULL);
    gtk_box_pack_start(GTK_BOX(vbox), browser->notebook, TRUE, TRUE, 0);
    
    browser->status_bar = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(browser->status_bar), 0);
    gtk_label_set_ellipsize(GTK_LABEL(browser->status_bar), PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(browser->status_bar, 4);
    gtk_box_pack_start(GTK_BOX(vbox), browser->status_bar, FALSE, FALSE, 2);
    
    gtk_widget_show_all(browser->window);
    gtk_widget_hide(browser->stop_btn);
    
    create_new_tab(HOME_PAGE);
    browser->initialized = TRUE;
}

int main(int argc, char *argv[]) {
    gtk_init(&argc, &argv);
    build_ui();
    if (argc > 1) {
        gchar *uri = make_uri(argv[1]);
        WebKitWebView *wv = get_current_webview();
        if (is_valid_webview(wv)) webkit_web_view_load_uri(wv, uri);
        g_free(uri);
    }
    gtk_main();
    g_free(browser);
    return 0;
}
