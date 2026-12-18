/*
 * gfx.c : main function and graphic related functions.
 *
 * Copyright (C) 2003 Pluto Yang <yangyj.ee@gmail.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "sokoban.h"

/* Global variables */

/* Board layout */
tboard board;

/* Character position */
int char_x, char_y;

int steps, pushes, boxes_left;

int level_no;

gboolean auto_move; /* Unset this to cancel playback or mouse_move. */
int auto_steps;

int game_state;

char steps_his[MAX_STEP];

struct level_info *level_result;
int level_result_size;

int box_x, box_y;

/* Level whose board is currently shown, 0 if none */
int loaded_level;

GtkWidget *draw_area;
GtkWidget *label_bar;
GdkTexture *textures[PIXMAP_COUNT];

static GMainLoop *main_loop;

static char* pxm_name[PIXMAP_COUNT] = {DATADIR"/images/space32.xpm",
	DATADIR"/images/pos32.xpm", DATADIR"/images/wall32.xpm",
	DATADIR"/images/box32.xpm", DATADIR"/images/box_32.xpm",
	DATADIR"/images/worker32.xpm", DATADIR"/images/worker_32.xpm",
	DATADIR"/images/sel32.xpm", DATADIR"/images/sel_32.xpm"};

static GSimpleAction *next_level_action;
static GSimpleAction *prior_level_action;

/* menu actions and their handlers */
static const struct {
	const char *name;
	void (*callback)(void);
} menu_actions[] = {
	{ "restart",       restart },
	{ "next-level",    next_level },
	{ "prior-level",   prior_level },
	{ "goto-level",    goto_level },
	{ "quit",          goodbye },
	{ "undo-move",     undo_move },
	{ "redo-move",     redo_move },
	{ "replay-bp",     replay_bp },
	{ "replay-bm",     replay_bm },
	{ "cancel-replay", cancel_replay },
	{ "auto-solve",    auto_solve },
	{ "about",         about },
};

static const struct {
	guint keyval;
	const char *action;
} shortcuts[] = {
	{ GDK_KEY_r, "win.restart" },
	{ GDK_KEY_n, "win.next-level" },
	{ GDK_KEY_p, "win.prior-level" },
	{ GDK_KEY_q, "win.quit" },
	{ GDK_KEY_u, "win.undo-move" },
	{ GDK_KEY_e, "win.redo-move" },
	{ GDK_KEY_s, "win.auto-solve" },
};

static GMenuModel *build_menubar_model(void)
{
	GMenu *menubar, *file, *file_quit, *moves;

	menubar = g_menu_new();

	file = g_menu_new();
	g_menu_append(file, "_Restart", "win.restart");
	g_menu_append(file, "_Next Level", "win.next-level");
	g_menu_append(file, "_Prior Level", "win.prior-level");
	g_menu_append(file, "_Go to Level...", "win.goto-level");
	file_quit = g_menu_new();
	g_menu_append(file_quit, "_Quit", "win.quit");
	g_menu_append_section(file, NULL, G_MENU_MODEL(file_quit));
	g_object_unref(file_quit);
	g_menu_append_submenu(menubar, "_File", G_MENU_MODEL(file));
	g_object_unref(file);

	moves = g_menu_new();
	g_menu_append(moves, "_Undo move", "win.undo-move");
	g_menu_append(moves, "R_edo move", "win.redo-move");
	g_menu_append(moves, "Replay best push", "win.replay-bp");
	g_menu_append(moves, "Replay best move", "win.replay-bm");
	g_menu_append(moves, "Cancel replay", "win.cancel-replay");
	g_menu_append(moves, "_Auto solve", "win.auto-solve");
	g_menu_append_submenu(menubar, "_Moves", G_MENU_MODEL(moves));
	g_object_unref(moves);

	return G_MENU_MODEL(menubar);
}

static GMenuModel *build_help_menu_model(void)
{
	GMenu *menubar = g_menu_new(), *help = g_menu_new();

	g_menu_append(help, "_About", "win.about");
	g_menu_append_submenu(menubar, "_Help", G_MENU_MODEL(help));
	g_object_unref(help);
	return G_MENU_MODEL(menubar);
}

static void action_activated(GSimpleAction *action, GVariant *parameter, gpointer callback)
{
	((void (*)(void)) callback)();
}

static GActionGroup *build_actions(void)
{
	GSimpleActionGroup *group;
	guint i;

	group = g_simple_action_group_new();
	for (i = 0; i < G_N_ELEMENTS(menu_actions); i++)
	{
		GSimpleAction *action = g_simple_action_new(menu_actions[i].name, NULL);
		g_signal_connect(action, "activate", G_CALLBACK(action_activated),
			(gpointer) menu_actions[i].callback);
		g_action_map_add_action(G_ACTION_MAP(group), G_ACTION(action));
		g_object_unref(action);
	}
	next_level_action = G_SIMPLE_ACTION(
		g_action_map_lookup_action(G_ACTION_MAP(group), "next-level"));
	prior_level_action = G_SIMPLE_ACTION(
		g_action_map_lookup_action(G_ACTION_MAP(group), "prior-level"));
	return G_ACTION_GROUP(group);
}

void refresh_level_actions (void)
{
	if (next_level_action)
		g_simple_action_set_enabled(next_level_action, level_exists(level_no + 1));
	if (prior_level_action)
		g_simple_action_set_enabled(prior_level_action, level_exists(level_no - 1));
}

static GtkEventController *build_shortcuts(void)
{
	GtkEventController *controller;
	guint i;

	controller = gtk_shortcut_controller_new();
	gtk_shortcut_controller_set_scope(GTK_SHORTCUT_CONTROLLER(controller),
		GTK_SHORTCUT_SCOPE_GLOBAL);
	for (i = 0; i < G_N_ELEMENTS(shortcuts); i++)
	{
		GtkShortcut *shortcut = gtk_shortcut_new(
			gtk_keyval_trigger_new(shortcuts[i].keyval, 0),
			gtk_named_action_new(shortcuts[i].action));
		gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(controller), shortcut);
	}
	return controller;
}

static void hide_window(GtkWindow *window, gpointer data)
{
	gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
}

void about(void)
{
	static GtkWidget *window = NULL;
	GtkWidget *vbox;
	GtkWidget *label;
	GtkWidget *button;

	if (!window)
	{
		/* create a new window */
		window = gtk_window_new();
		gtk_window_set_title(GTK_WINDOW(window), "About");
		gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
		g_signal_connect(window, "close-request", G_CALLBACK(hide_window), NULL);

		vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
		gtk_widget_set_margin_top(vbox, 15);
		gtk_widget_set_margin_bottom(vbox, 15);
		gtk_widget_set_margin_start(vbox, 15);
		gtk_widget_set_margin_end(vbox, 15);
		gtk_window_set_child(GTK_WINDOW(window), vbox);

		label = gtk_label_new("Cangkufan");
		gtk_widget_set_size_request(label, 300, 30);
		gtk_box_append(GTK_BOX(vbox), label);

		label = gtk_label_new(
"            Cangkufan (Sokoban) for Gtk+\n\n\
(C) 2003 Pluto Yang\n\
Contributors:\n\
   Pluto Yang\n\
   Sliper Gu\n\n\
            Homepage: http://github.com/setarcos/cangkufan");

		gtk_box_append(GTK_BOX(vbox), label);

		/* create a button with the label "OK" */
		button = gtk_button_new_with_label("OK");
		gtk_widget_set_halign(button, GTK_ALIGN_CENTER);
		g_signal_connect_swapped(button, "clicked", G_CALLBACK(hide_window), window);
		gtk_box_append(GTK_BOX(vbox), button);

		/* make it the default button (ENTER will activate it) */
		gtk_window_set_default_widget(GTK_WINDOW(window), button);
	}

	gtk_window_present(GTK_WINDOW(window));
}

static GtkWidget *goto_window, *goto_entry;

static void goto_level_ok(GtkWidget *widget, gpointer data)
{
	const char *text = gtk_editable_get_text(GTK_EDITABLE(goto_entry));
	char *end;
	long number = strtol(text, &end, 10);

	if ((text != end) && (*end == '\0') && level_exists((int) number))
	{
		hide_window(GTK_WINDOW(goto_window), NULL);
		level_change((int) number);
	}
	else
		show_message("No such level");
}

void goto_level(void)
{
	GtkWidget *vbox, *label, *button;

	if (!goto_window)
	{
		goto_window = gtk_window_new();
		gtk_window_set_title(GTK_WINDOW(goto_window), "Go to Level");
		gtk_window_set_resizable(GTK_WINDOW(goto_window), FALSE);
		g_signal_connect(goto_window, "close-request", G_CALLBACK(hide_window), NULL);

		vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
		gtk_widget_set_margin_top(vbox, 15);
		gtk_widget_set_margin_bottom(vbox, 15);
		gtk_widget_set_margin_start(vbox, 15);
		gtk_widget_set_margin_end(vbox, 15);
		gtk_window_set_child(GTK_WINDOW(goto_window), vbox);

		label = gtk_label_new("Level number:");
		gtk_box_append(GTK_BOX(vbox), label);

		goto_entry = gtk_entry_new();
		g_signal_connect(goto_entry, "activate", G_CALLBACK(goto_level_ok), NULL);
		gtk_box_append(GTK_BOX(vbox), goto_entry);

		button = gtk_button_new_with_label("OK");
		gtk_widget_set_halign(button, GTK_ALIGN_CENTER);
		g_signal_connect(button, "clicked", G_CALLBACK(goto_level_ok), NULL);
		gtk_box_append(GTK_BOX(vbox), button);
		gtk_window_set_default_widget(GTK_WINDOW(goto_window), button);
	}

	gtk_editable_set_text(GTK_EDITABLE(goto_entry), "");
	gtk_window_present(GTK_WINDOW(goto_window));
	gtk_widget_grab_focus(goto_entry);
}

/* The board widget: draws the whole board from the tile textures. */
typedef struct _SokoBoard SokoBoard;
typedef struct _SokoBoardClass SokoBoardClass;

struct _SokoBoard { GtkWidget parent_instance; };
struct _SokoBoardClass { GtkWidgetClass parent_class; };

G_DEFINE_TYPE(SokoBoard, soko_board, GTK_TYPE_WIDGET)

static void soko_board_measure(GtkWidget *widget, GtkOrientation orientation,
	int for_size, int *minimum, int *natural, int *minimum_baseline,
	int *natural_baseline)
{
	*minimum = *natural = (orientation == GTK_ORIENTATION_HORIZONTAL ?
		W_BOARD : H_BOARD) * TILE_SIZE;
}

static void soko_board_snapshot(GtkWidget *widget, GtkSnapshot *snapshot)
{
	int i, j;

	for (i = 0; i < W_BOARD; i++)
		for (j = 0; j < H_BOARD; j++)
		{
			GdkTexture *texture = textures[board[i][j] % PIXMAP_COUNT];
			graphene_rect_t rect = GRAPHENE_RECT_INIT(
				i * TILE_SIZE, j * TILE_SIZE, TILE_SIZE, TILE_SIZE);
			if (texture)
				gtk_snapshot_append_texture(snapshot, texture, &rect);
		}
}

static void soko_board_class_init(SokoBoardClass *klass)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

	widget_class->measure = soko_board_measure;
	widget_class->snapshot = soko_board_snapshot;
}

static void soko_board_init(SokoBoard *self)
{
}

static void init_gfx (void)
{
	int i;

	for (i = 0; i < PIXMAP_COUNT; i++)
	{
		GError *error = NULL;
		textures[i] = gdk_texture_new_from_filename(pxm_name[i], &error);
		if (!textures[i])
		{
			g_warning("Cannot load %s: %s", pxm_name[i], error->message);
			g_clear_error(&error);
		}
	}
}

void invalidate_xy(int x, int y)
{
	gtk_widget_queue_draw(draw_area);
}

void repaint_all (void)
{
	gtk_widget_queue_draw(draw_area);
}

static gboolean delete_event( GtkWindow *window,
							  gpointer   data )
{
	g_main_loop_quit (main_loop);
	return FALSE;
}

void goodbye (void)
{
	g_main_loop_quit (main_loop);
}

static gboolean key_pressed (GtkEventControllerKey *controller, guint keyval,
	guint keycode, GdkModifierType state, gpointer data)
{
	if (solving)
		return TRUE;

	if (game_state == GM_BOX_SEL) /* a box have been selected */
	{
		game_state = GM_NORMAL;
		board[box_x][box_y] -= (SOKO_SEL - SOKO_BOX);
		invalidate_xy(box_x, box_y);
	}

	switch(keyval)
	{
		case GDK_KEY_Left:
			key_move (0, DRAW_NORMAL);  /* move left */
			break;
		case GDK_KEY_Right:
			key_move (1, DRAW_NORMAL);  /* move right */
			break;
		case GDK_KEY_Up:
			key_move (2, DRAW_NORMAL);  /* move up */
			break;
		case GDK_KEY_Down:
			key_move (3, DRAW_NORMAL);  /* move down */
			break;
		case GDK_KEY_BackSpace:
			undo_move ();
			break;
		case GDK_KEY_Page_Up:
			if (level_exists(level_no - 1))
				prior_level ();
			break;
		case GDK_KEY_Page_Down:
			if (level_exists(level_no + 1))
				next_level ();
			break;
		default:
			/* Not ours */
			return FALSE;
	}

	return TRUE;
}

/* player pressed mouse button */
static void button_press (GtkGestureClick *gesture, int n_press,
	double px, double py, gpointer data)
{
	int x, y;
	static char path[MAX_STEP];

	/* ignore double- and triple clicks */
	if (n_press > 1)
		return;

	if (solving)
		return;

	if (auto_move)
	{
		auto_move = FALSE;
		return;
	}

	x = (int)px / TILE_SIZE;
	y = (int)py / TILE_SIZE;

	if ((x >= W_BOARD) || (y >= H_BOARD)) return;

	if ((board[x][y] == SOKO_NONE) || (board[x][y] == SOKO_CONT)
		|| (board[x][y] == SOKO_WORKER) || (board[x][y] == SOKO_WORKER2))
	{
		if (game_state == GM_NORMAL) /* Character moves */
		{
			if (try_go_xy(board, x, y, char_x, char_y, path))
			{
			//	printf("%s\n", path);
				replay(path);
			}
		}
		if (game_state == GM_BOX_SEL) /* Box moves */
		{
			game_state = GM_NORMAL;
			board[box_x][box_y] -= (SOKO_SEL - SOKO_BOX);
			invalidate_xy(box_x, box_y);
			if (try_push_xy(board, x, y, path))
			{
		//		printf("%s\n", path);
				replay(path);
			}
		}
	}
	if ((board[x][y] == SOKO_BOX) || (board[x][y] == SOKO_BOX2)
		|| (board[x][y] == SOKO_SEL) || (board[x][y] == SOKO_SEL2))
	{
		if (game_state == GM_NORMAL)
		{
			game_state = GM_BOX_SEL;
			box_x = x;
			box_y = y;
			board[x][y] += (SOKO_SEL - SOKO_BOX);
			invalidate_xy(x, y);
			return;
		}
		if (game_state == GM_BOX_SEL)
		{
			board[box_x][box_y] -= (SOKO_SEL - SOKO_BOX);
			invalidate_xy(box_x, box_y);
			game_state = GM_NORMAL;
			if ((box_x != x) || (box_y != y))
			{
				board[x][y] += (SOKO_SEL - SOKO_BOX);
				invalidate_xy(x, y);
				game_state = GM_BOX_SEL;
				box_x = x;
				box_y = y;
			}
		}
	}
}


void show_message (const char *msg)
{
	gtk_label_set_label (GTK_LABEL (label_bar), msg);
}

void refresh_status (void)
{
	gchar *buff;

	if (loaded_level != level_no)
	{
		gtk_label_set_label (GTK_LABEL (label_bar), "No level loaded");
		return;
	}

	buff = g_strdup_printf ("%s   Best steps: %d, Best pushes: %d,\
	Level: %d, Steps: %d, Pushes: %d",
		level_result[level_no].solved ? "Solved!" : "Unsolved!",
		level_result[level_no].best_steps,
		level_result[level_no].best_pushes,
		level_no, steps, pushes);
	gtk_label_set_label (GTK_LABEL (label_bar), buff);
	g_free (buff);
}

int main( int   argc,
		  char *argv[] )
{
	GtkWidget *window;
	GtkWidget *box1;
	GtkWidget *menubar;
	GtkWidget *menubar_box;
	GtkEventController *keys;
	GtkGesture *click;

	gtk_init ();

	window = gtk_window_new ();

	gtk_window_set_title (GTK_WINDOW (window), "推箱子");
	gtk_window_set_resizable(GTK_WINDOW(window), FALSE);

	g_signal_connect (G_OBJECT (window), "close-request",
			  G_CALLBACK (delete_event), NULL);
	gtk_widget_insert_action_group (window, "win", build_actions());
	gtk_widget_add_controller (window, build_shortcuts());

	keys = gtk_event_controller_key_new ();
	g_signal_connect (keys, "key-pressed", G_CALLBACK (key_pressed), NULL);
	gtk_widget_add_controller (window, keys);

	gtk_widget_set_margin_start (window, 1);
	gtk_widget_set_margin_end (window, 1);
	gtk_widget_set_margin_top (window, 1);
	gtk_widget_set_margin_bottom (window, 1);

	box1 = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

	gtk_window_set_child (GTK_WINDOW (window), box1);

	/* create the menus and put them into box; Help is aligned to the right */
	menubar_box = gtk_center_box_new ();
	menubar = gtk_popover_menu_bar_new_from_model (build_menubar_model ());
	gtk_center_box_set_start_widget (GTK_CENTER_BOX (menubar_box), menubar);
	menubar = gtk_popover_menu_bar_new_from_model (build_help_menu_model ());
	gtk_center_box_set_end_widget (GTK_CENTER_BOX (menubar_box), menubar);
	gtk_box_append (GTK_BOX (box1), menubar_box);


	draw_area = g_object_new (soko_board_get_type (), NULL);
	gtk_widget_set_focusable (draw_area, TRUE);
	click = gtk_gesture_click_new ();
	gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click), GDK_BUTTON_PRIMARY);
	g_signal_connect (click, "pressed", G_CALLBACK (button_press), NULL);
	gtk_widget_add_controller (draw_area, GTK_EVENT_CONTROLLER (click));
	gtk_box_append (GTK_BOX (box1), draw_area);


	/* Status to display numbers of pushs and steps */
	label_bar = gtk_label_new ("Level: 1, Steps: 0, Pushes: 0");
	gtk_box_append (GTK_BOX (box1), label_bar);

	/* Rest in gtk_main and wait for the fun to begin! */

	main_loop = g_main_loop_new (NULL, FALSE);

	init_gfx ();
	load_steps ();

	gtk_window_present (GTK_WINDOW (window));
	gtk_widget_grab_focus (draw_area);

	g_main_loop_run (main_loop);
	g_main_loop_unref (main_loop);

	save_steps ();
	return 0;
}
