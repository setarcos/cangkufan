/*
 * level.c : level management.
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <sys/stat.h>

#include "sokoban.h"

static int wall_at (tboard b, int x, int y)
{
	if ((x < 0) || (x >= W_BOARD)) return 1;
	if ((y < 0) || (y >= H_BOARD)) return 1;
	if (b[x][y] % PIXMAP_COUNT == SOKO_WALL) return 1;
	return 0;
}

int is_wall (int x, int y)
{
	return wall_at (board, x, y);
}

void restart (void)
{
	level_change (level_no);
}

void next_level (void)
{
	level_change (level_no + 1);
}

void prior_level (void)
{
	level_change (level_no - 1);
}

int load_level (char* levelname)
{
	FILE *fp;
	tboard tmp_board;
	char rows[H_BOARD][W_BOARD + 1];
	int row_w[H_BOARD];
	char buf[1024];
	int i, j, k, width, height, max_width, offset;


	fp = fopen (levelname, "r");
	if (fp == NULL) return -1;

	height = 0;
	max_width = 0;
	while (fgets (buf, sizeof (buf), fp) != NULL)
	{
		width = strlen (buf);

		/* Strip end of line */
		while ((width > 0) && ((buf[width-1] == '\r') || (buf[width-1] == '\n')))
			buf[--width] = 0;

		/* Ignore empty lines and comment lines (level titles) */
		if (width == 0) continue;
		if ((buf[0] == ';') || (buf[0] == '\'')) continue;
		for (i = 0; (i < width) && (buf[i] == ' '); i++);
		if (i == width) continue;

		if (width > W_BOARD) { fclose(fp); return -1; } /* Invalid level file */
		if (height >= H_BOARD) { fclose(fp); return -1; } /* Too tall */

		for (i = 0; i < width; i++)
		{
			switch (buf[i])
			{
				case ' ':
				case '#':	/* Wall */
				case '.':	/* Container */
				case '$':	/* Box */
				case '@':	/* Worker */
				case '*':	/* Box over container */
				case '+':	/* Worker over container */
					break;
				default:
					fclose(fp);
					return -2;  /* Invalid level file */
			}
		}

		memcpy (rows[height], buf, width + 1);
		row_w[height] = width;
		height++;
		if (width > max_width) max_width = width;
	}
	fclose(fp);

	if (height == 0) return -2;  /* No level rows found */

	for (i = 0; i < W_BOARD; i++)
		for (j = 0; j < H_BOARD; j++)
			tmp_board[i][j] = SOKO_WALL;	/* Initial value */

	/* Center the level, keeping the relative indentation of each row */
	offset = (W_BOARD - max_width) / 2;
	k = (H_BOARD - height) / 2;
	for (i = 0; i < height; i++)
		for (j = 0; j < row_w[i]; j++)
		{
			char c = rows[i][j];
			tmp_board[offset + j][k + i] =
				(c == ' ') ? SOKO_NONE :
				(c == '#') ? SOKO_WALL :
				(c == '.') ? SOKO_CONT :
				(c == '$') ? SOKO_BOX :
				(c == '@') ? SOKO_WORKER :
				(c == '*') ? SOKO_BOX2 :
				SOKO_WORKER2;
		}

	/* Remove outer wall */
	for (i = 0; i < W_BOARD; i++)
		for (j = 0; j < H_BOARD; j++)
			if ((wall_at(tmp_board, i-1, j-1)) &&
					(wall_at(tmp_board, i, j-1)) &&
					(wall_at(tmp_board, i+1, j-1)) &&
					(wall_at(tmp_board, i-1, j)) &&
					(wall_at(tmp_board, i+1, j)) &&
					(wall_at(tmp_board, i-1, j+1)) &&
					(wall_at(tmp_board, i, j+1)) &&
					(wall_at(tmp_board, i+1, j+1)))
				tmp_board[i][j] = tmp_board[i][j] + PIXMAP_COUNT;

	boxes_left = 0;
	for (i = 0; i < W_BOARD; i++)
		for (j = 0; j < H_BOARD; j++)
		{
			if (tmp_board[i][j] > PIXMAP_COUNT) tmp_board[i][j] = SOKO_OUTER;

			/* Get the number of boxes left */
			if (tmp_board[i][j] == SOKO_BOX) boxes_left++;

			/* Get the character position */
			if ((tmp_board[i][j] == SOKO_WORKER) || (tmp_board[i][j] == SOKO_WORKER2))
			{
				char_x = i;
				char_y = j;
			}
		}

	/* Commit the new board */
	memcpy (board, tmp_board, sizeof (board));

	/* Initial the start values */
	steps = 0;
	pushes = 0;
	game_state = GM_NORMAL;
	return 0;
}

gboolean level_exists (int number)
{
	gchar *filename;
	gboolean exists;

	if (number < 1) return FALSE;
	filename = g_strdup_printf ( DATADIR "/levels/%i.xsb", number);
	exists = (access (filename, R_OK) == 0);
	g_free (filename);
	return exists;
}

/* Highest level number present in the levels directory, 0 if none. */
int level_max_number (void)
{
	GDir *dir;
	const gchar *name;
	int max = 0;

	dir = g_dir_open (DATADIR "/levels", 0, NULL);
	if (dir == NULL) return 0;

	while ((name = g_dir_read_name (dir)) != NULL)
	{
		gchar *end;
		long number = strtol (name, &end, 10);

		if ((end == name) || strcmp (end, ".xsb") != 0) continue;
		if ((number < 1) || (number > G_MAXINT)) continue;
		if (number > max) max = number;
	}
	g_dir_close (dir);
	return max;
}

static void level_result_reserve (int count)
{
	if (count <= level_result_size) return;
	level_result = g_renew (struct level_info, level_result, count);
	memset (level_result + level_result_size, 0,
		(count - level_result_size) * sizeof (struct level_info));
	level_result_size = count;
}

/* Hash of the level file content; 0 means unavailable. */
static guint32 level_hash (const char *filename)
{
	gchar *contents;
	gsize length, digest_len = 32;
	GChecksum *checksum;
	guchar digest[32];
	guint32 hash;

	if (!g_file_get_contents (filename, &contents, &length, NULL))
		return 0;

	checksum = g_checksum_new (G_CHECKSUM_SHA256);
	g_checksum_update (checksum, (const guchar *) contents, length);
	g_checksum_get_digest (checksum, digest, &digest_len);
	g_checksum_free (checksum);
	g_free (contents);

	memcpy (&hash, digest, sizeof (hash));
	return hash ? hash : 1; /* 0 is reserved for "no hash recorded" */
}

/* Discard the record and replays of a level that has been modified. */
static void invalidate_level_result (int number)
{
	gchar *filename;

	level_result[number].solved = FALSE;
	level_result[number].best_steps = 0;
	level_result[number].best_pushes = 0;

	filename = g_strdup_printf ("%s/.sokoban/%d.move", getenv("HOME"), number);
	g_remove (filename);
	g_free (filename);

	filename = g_strdup_printf ("%s/.sokoban/%d.push", getenv("HOME"), number);
	g_remove (filename);
	g_free (filename);
}

int level_change (int number)
{
	int tmp;
	guint32 hash;
	gchar *filename;

	if (game_state == GM_BOX_SEL) /* Box moves */
	{
		game_state = GM_NORMAL;
		board[box_x][box_y] -= (SOKO_SEL - SOKO_BOX);
		invalidate_xy(box_x, box_y);
	}

	if (number < 1) return -1;

	filename = g_strdup_printf ( DATADIR "/levels/%i.xsb", number);
	tmp = load_level(filename);
	if (tmp)
	{
		fprintf (stderr, "Cannot load level %s\n", filename);
		g_free (filename);
		/* Keep the current board and status bar consistent */
		refresh_status ();
		refresh_level_actions ();
		return tmp; /* Level file missing or corrupted */
	}
	level_no = number;
	loaded_level = number;
	level_result_reserve (number + 1);

	/* Drop the old record if the level file has changed. */
	hash = level_hash (filename);
	if (hash)
	{
		if (level_result[number].hash && level_result[number].hash != hash)
			invalidate_level_result (number);
		level_result[number].hash = hash;
	}

	repaint_all ();
	refresh_status ();
	refresh_level_actions ();
	g_free (filename);
	return 0;
}

	/* Load initial level and position */
void load_steps (void)
{
	gchar *filename, *dirname;
	FILE *fp;
	int i, max_level, count;

	/* Load saved records first so level_change() can validate them. */
	filename = g_strdup_printf ("%s/.sokoban/high_score", getenv("HOME"));
	if (access (filename, R_OK) == 0)
	{
		count = 0;
		fp = fopen (filename, "r");
		if ((fp != NULL) && (fread (&count, sizeof (count), 1, fp) == 1) &&
				(count >= 0) && (count <= 100000) &&
				(fseek (fp, 0, SEEK_END) == 0) &&
				(ftell (fp) == (long) (sizeof (count) +
					(gsize) count * sizeof (struct level_info))))
		{
			level_result_reserve (count);
			if ((count > 0) &&
					((fseek (fp, sizeof (count), SEEK_SET) != 0) ||
					 (fread (level_result, sizeof (struct level_info), count, fp) != (size_t) count)))
				memset (level_result, 0, level_result_size * sizeof (struct level_info));
		}
		if (fp != NULL) fclose (fp);
	}
	g_free (filename);

	max_level = level_max_number ();
	level_result_reserve (max_level + 1);

	filename = g_strdup_printf ( "%s/.sokoban/default", getenv("HOME"));
	if (access (filename, R_OK))
	{
		dirname = g_strdup_printf ("%s/.sokoban", getenv("HOME"));
		mkdir (dirname, 0777); /* Use system umask ? */
		level_no = 1;
		level_change (1);
		g_free (dirname);
	}
	else
	{
		fp = fopen (filename, "r");
		if (fscanf (fp, "%d", &level_no) != 1)
			level_no = 1;
		if (level_change (level_no))
		{
			/* The saved level has been removed: fall back to the first
			 * level that still exists, if any. */
			for (i = 1; i <= max_level; i++)
				if (level_exists (i))
				{
					level_change (i);
					break;
				}
		}

		if (fscanf (fp, "%s", steps_his) == 1) /* Possible overflow */
		{
			for (i = 0; i < strlen(steps_his); i++)
			{
				/* if something is wrong */
				if (key_move(steps_his[i] % 4, NO_DRAW))
				{
					level_change (level_no); /* Reload level */
					break;
				}
			}
			repaint_all ();
		}
		fclose (fp);
	}
	g_free (filename);

	refresh_status ();
}

	/* Save current level and postion */
void save_steps (void)
{
	gchar *filename;
	FILE *fp;

	filename = g_strdup_printf ("%s/.sokoban/default", getenv("HOME"));

	steps_his[steps] = 0; /* Terminate this string */

	if ((fp = fopen (filename, "w")) != NULL)
		fprintf (fp, "%d\n%s", level_no, steps_his);
	fclose (fp);
	g_free (filename);

	filename = g_strdup_printf ("%s/.sokoban/high_score", getenv("HOME"));
	if ((fp = fopen (filename, "w")) != NULL)
	{
		fwrite (&level_result_size, sizeof (level_result_size), 1, fp);
		fwrite (level_result, sizeof (struct level_info), level_result_size, fp);
	}
	fclose(fp);
	g_free (filename);
}

void save_his (int best)
{
	gchar *filename;
	FILE *fp;

	if (best == BEST_MOVE)
		filename = g_strdup_printf ("%s/.sokoban/%d.move", getenv("HOME"), level_no);
	if (best == BEST_PUSH)
		filename = g_strdup_printf ("%s/.sokoban/%d.push", getenv("HOME"), level_no);
	steps_his[steps] = 0;
	if ((fp = fopen (filename, "w")) != NULL)
		fprintf (fp, "%s", steps_his);
	fclose (fp);
	g_free (filename);
}

void replay_best (int best)
{
	gchar *filename;
	FILE *fp;

	level_change (level_no);
	if (best == BEST_MOVE)
		filename = g_strdup_printf ("%s/.sokoban/%d.move", getenv("HOME"), level_no);
	if (best == BEST_PUSH)
		filename = g_strdup_printf ("%s/.sokoban/%d.push", getenv("HOME"), level_no);
	if ((fp = fopen (filename, "r")) != NULL)
		fscanf (fp, "%s", steps_his);
	fclose (fp);
	g_free (filename);
	replay (steps_his);
}

void replay_bp (void)
{
	replay_best (BEST_PUSH);
}

void replay_bm (void)
{
	replay_best (BEST_MOVE);
}

void cancel_replay (void)
{
	auto_move = FALSE;
}

	/* Update high scores */
/* int update_level (void)
{
}

*/

/*
int main(void)
{
	int i, j;

	i = load_level("levels/1.xsb");

	if (i)
	{
		printf (":(, %d\n", i);
		return -1;
	}

	for (i = 0; i < H_BOARD; i++)
	{
		for (j =0; j < W_BOARD; j++)
			printf("%2d", board[i][j]);
		printf("\n");
	}
	return 0;
}

*/
