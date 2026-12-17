/*
 * solver.c : automatic level solver.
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

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sokoban.h"

#define N_CELLS (W_BOARD * H_BOARD)
#define MAX_BOXES 64
#define DIST_INF 0xFFFF
#define COST_INF 1000000


volatile gboolean solve_cancel = FALSE;

static const int solver_dx[4] = { -1, 1, 0, 0 };
static const int solver_dy[4] = { 0, 0, -1, 1 };

/* Directions are numbered as in moves.c: 0 left, 1 right, 2 up, 3 down. */

typedef struct
{
	int32_t parent;
	int32_t f;
	uint16_t player;	/* actual worker position after reaching this state */
	uint16_t canon;		/* canonical (minimum) reachable cell, for hashing */
	uint16_t push_from;	/* cell the box was pushed from */
	uint16_t g;		/* pushes used so far */
	uint16_t h;		/* heuristic (minimum matching push distance) */
	uint8_t dir;		/* push direction */
	uint8_t pad;
} SolveNode;

typedef struct
{
	int nboxes;
	int ngoals;
	int weight;
	uint32_t max_nodes;
	uint8_t wall[N_CELLS];
	uint8_t goal[N_CELLS];
	uint8_t alive[N_CELLS];	/* cell from which a box can reach some goal */
	int16_t nbr[N_CELLS][4];
	int goal_cells[MAX_BOXES];
	uint16_t static_dist[MAX_BOXES][N_CELLS];

	/* scratch for worker flood fills */
	uint32_t flood_stamp[N_CELLS];
	uint32_t flood_token;

	/* scratch for the per-state relaxed distance computation */
	uint32_t stamp[N_CELLS];
	uint16_t sdist[N_CELLS];
	uint32_t token;
	int cost[MAX_BOXES + 1][MAX_BOXES + 1];

	SolveNode *nodes;
	uint16_t *boxdata;
	uint32_t node_count;
	uint32_t node_cap;

	uint32_t *table;	/* open addressing, stores node index + 1 */
	uint32_t table_size;

	uint32_t *heap;
	uint32_t heap_size;
	uint32_t heap_cap;
} Solver;

static int cell_hash (int x, int y)
{
	return y * W_BOARD + x;
}

static void init_static (Solver *s, tboard b, uint16_t *boxes, int *nboxes,
	int *player)
{
	int x, y, d;

	memset (s->wall, 0, sizeof (s->wall));
	memset (s->goal, 0, sizeof (s->goal));
	*nboxes = 0;
	s->ngoals = 0;
	*player = -1;

	for (y = 0; y < H_BOARD; y++)
		for (x = 0; x < W_BOARD; x++)
		{
			int c = cell_hash (x, y);
			int val = b[x][y];
			int base = val % PIXMAP_COUNT;

			if ((val == SOKO_OUTER) || (base == SOKO_WALL))
			{
				s->wall[c] = 1;
				continue;
			}
			if ((base == SOKO_CONT) || (base == SOKO_BOX2)
					|| (base == SOKO_WORKER2) || (base == SOKO_SEL2))
			{
				s->goal[c] = 1;
				s->ngoals++;
			}
			if ((base == SOKO_BOX) || (base == SOKO_BOX2)
					|| (base == SOKO_SEL) || (base == SOKO_SEL2))
			{
				if (*nboxes < MAX_BOXES)
					boxes[*nboxes] = c;
				(*nboxes)++;
			}
			if ((base == SOKO_WORKER) || (base == SOKO_WORKER2))
				*player = c;
		}

	for (y = 0; y < H_BOARD; y++)
		for (x = 0; x < W_BOARD; x++)
		{
			int c = cell_hash (x, y);
			for (d = 0; d < 4; d++)
			{
				int nx = x + solver_dx[d];
				int ny = y + solver_dy[d];
				if ((nx < 0) || (nx >= W_BOARD) || (ny < 0) || (ny >= H_BOARD))
					s->nbr[c][d] = -1;
				else
					s->nbr[c][d] = cell_hash (nx, ny);
			}
		}
}

/* For every goal, compute the minimum number of pushes needed to bring a
 * box from each cell to that goal, ignoring the other boxes and treating
 * all non-wall cells as reachable by the worker. */
static void compute_distances (Solver *s)
{
	int c, d, j, gcount = 0;

	for (c = 0; c < N_CELLS; c++)
	{
		s->alive[c] = 0;
		if (s->goal[c] && !s->wall[c] && (gcount < MAX_BOXES))
			s->goal_cells[gcount++] = c;
	}

	for (j = 0; j < gcount; j++)
	{
		uint16_t *dist = s->static_dist[j];
		int queue[N_CELLS];
		int head = 0, tail = 0;

		for (c = 0; c < N_CELLS; c++)
			dist[c] = DIST_INF;
		dist[s->goal_cells[j]] = 0;
		queue[tail++] = s->goal_cells[j];

		while (head < tail)
		{
			c = queue[head++];
			for (d = 0; d < 4; d++)
			{
				int p = s->nbr[c][d ^ 1];
				int pc;

				if ((p < 0) || s->wall[p] || (dist[p] != DIST_INF))
					continue;
				pc = s->nbr[p][d ^ 1];
				if ((pc < 0) || s->wall[pc]) continue;
				dist[p] = dist[c] + 1;
				queue[tail++] = p;
			}
		}

		for (c = 0; c < N_CELLS; c++)
			if (dist[c] != DIST_INF)
				s->alive[c] = 1;
	}
}

static gboolean has_box (const uint16_t *boxes, int n, int cell)
{
	int i;

	for (i = 0; i < n; i++)
		if (boxes[i] == cell) return TRUE;
	return FALSE;
}

static void sort_boxes (uint16_t *boxes, int n)
{
	int i, j;

	for (i = 1; i < n; i++)
	{
		uint16_t v = boxes[i];
		for (j = i; (j > 0) && (boxes[j - 1] > v); j--)
			boxes[j] = boxes[j - 1];
		boxes[j] = v;
	}
}

/* Flood fill the cells reachable by the worker; returns the minimum cell
 * index of the reachable region (canonical worker position). If reach is
 * not NULL it is filled with the reachable mask. */
static int flood_run (Solver *s, const uint8_t *occ, int start, uint8_t *reach)
{
	int queue[N_CELLS];
	int head = 0, tail = 0;
	int c, d, canon;
	uint32_t token;

	if (reach != NULL)
		memset (reach, 0, N_CELLS);
	if ((start < 0) || (start >= N_CELLS) || s->wall[start] || occ[start])
		return -1;

	s->flood_token++;
	if (s->flood_token == 0)
	{
		memset (s->flood_stamp, 0, sizeof (s->flood_stamp));
		s->flood_token = 1;
	}
	token = s->flood_token;

	s->flood_stamp[start] = token;
	if (reach != NULL) reach[start] = 1;
	queue[tail++] = start;
	canon = start;
	while (head < tail)
	{
		c = queue[head++];
		if (c < canon) canon = c;
		for (d = 0; d < 4; d++)
		{
			int nb = s->nbr[c][d];
			if ((nb < 0) || s->wall[nb] || occ[nb]) continue;
			if (s->flood_stamp[nb] == token) continue;
			s->flood_stamp[nb] = token;
			if (reach != NULL) reach[nb] = 1;
			queue[tail++] = nb;
		}
	}
	return canon;
}

/* Minimum cost matching given a square cost matrix (1-based). */
static int hungarian (Solver *s, int n)
{
	int u[MAX_BOXES + 1], v[MAX_BOXES + 1], p[MAX_BOXES + 1];
	int way[MAX_BOXES + 1], minv[MAX_BOXES + 1];
	uint8_t used[MAX_BOXES + 1];
	int i, j, j0;

	memset (u, 0, sizeof (u));
	memset (v, 0, sizeof (v));
	memset (p, 0, sizeof (p));
	memset (way, 0, sizeof (way));

	for (i = 1; i <= n; i++)
	{
		p[0] = i;
		j0 = 0;
		for (j = 0; j <= n; j++)
		{
			minv[j] = COST_INF * 4;
			used[j] = 0;
		}
		do
		{
			int i0 = p[j0], delta = COST_INF * 4, j1 = 0;

			used[j0] = 1;
			for (j = 1; j <= n; j++)
			{
				if (used[j]) continue;
				{
					int cur = s->cost[i0][j] - u[i0] - v[j];
					if (cur < minv[j])
					{
						minv[j] = cur;
						way[j] = j0;
					}
					if (minv[j] < delta)
					{
						delta = minv[j];
						j1 = j;
					}
				}
			}
			for (j = 0; j <= n; j++)
			{
				if (used[j])
				{
					u[p[j]] += delta;
					v[j] -= delta;
				}
				else
					minv[j] -= delta;
			}
			j0 = j1;
		}
		while (p[j0] != 0);
		do
		{
			int j1 = way[j0];
			p[j0] = p[j1];
			j0 = j1;
		}
		while (j0);
	}

	if (-v[0] >= COST_INF / 2) return -1;
	return -v[0];
}

/* Evaluate a box configuration: detect boxes that can never move and
 * compute a matching-based push lower bound with those frozen boxes acting
 * as permanent walls. Returns the bound, or -1 if the state is deadlocked. */
static int evaluate_state (Solver *s, const uint16_t *boxes)
{
	uint8_t can_h[MAX_BOXES];
	uint8_t can_v[MAX_BOXES];
	uint8_t frozen[MAX_BOXES];
	int8_t at[N_CELLS];
	int mov[MAX_BOXES], nmov = 0;
	int rem_goals[MAX_BOXES], ng = 0;
	int i, j, d, c, n;
	gboolean changed;

	memset (can_h, 0, s->nboxes);
	memset (can_v, 0, s->nboxes);
	memset (at, -1, sizeof (at));
	for (i = 0; i < s->nboxes; i++)
		at[boxes[i]] = i;

	changed = TRUE;
	while (changed)
	{
		changed = FALSE;
		for (i = 0; i < s->nboxes; i++)
		{
			if (can_h[i] && can_v[i]) continue;

			if (!can_h[i])
			{
				gboolean ok = TRUE;
				for (d = 0; d < 2; d++)
				{
					int nb = s->nbr[boxes[i]][d];
					if ((nb < 0) || s->wall[nb])
					{
						ok = FALSE;
						break;
					}
					if ((at[nb] >= 0) &&
							!can_h[at[nb]] && !can_v[at[nb]])
					{
						ok = FALSE;
						break;
					}
				}
				if (ok)
				{
					can_h[i] = 1;
					changed = TRUE;
				}
			}

			if (!can_v[i])
			{
				gboolean ok = TRUE;
				for (d = 2; d < 4; d++)
				{
					int nb = s->nbr[boxes[i]][d];
					if ((nb < 0) || s->wall[nb])
					{
						ok = FALSE;
						break;
					}
					if ((at[nb] >= 0) &&
							!can_h[at[nb]] && !can_v[at[nb]])
					{
						ok = FALSE;
						break;
					}
				}
				if (ok)
				{
					can_v[i] = 1;
					changed = TRUE;
				}
			}
		}
	}

	{
		int nfrozen = 0;

		for (i = 0; i < s->nboxes; i++)
		{
			frozen[i] = (!can_h[i] && !can_v[i]);
			if (frozen[i] && !s->goal[boxes[i]])
				return -1;
			if (frozen[i]) nfrozen++;
			else mov[nmov++] = i;
		}

		if (nmov == 0) return 0;

		for (c = 0; c < N_CELLS; c++)
		{
			if (!s->goal[c]) continue;
			if ((at[c] >= 0) && frozen[at[c]]) continue;
			if (ng < MAX_BOXES) rem_goals[ng++] = c;
		}
		if (ng < nmov) return -1;
		n = (ng > nmov) ? ng : nmov;
		if (n > MAX_BOXES) return -1;

		if (nfrozen == 0)
		{
			for (i = 0; i < nmov; i++)
				for (j = 0; j < ng; j++)
				{
					uint16_t dist = s->static_dist[j][boxes[mov[i]]];
					s->cost[i + 1][j + 1] = (dist == DIST_INF)
						? COST_INF : dist;
				}
			for (i = nmov + 1; i <= n; i++)
				for (j = 1; j <= n; j++)
					s->cost[i][j] = 0;
			return hungarian (s, n);
		}
	}

	/* cost[i][j]: relaxed pushes for movable box i to remaining goal j,
	 * with frozen boxes regarded as walls. */
	for (j = 0; j < ng; j++)
	{
		int queue[N_CELLS];
		int head = 0, tail = 0;
		int gcell = rem_goals[j];

		s->token++;
		if (s->token == 0)
		{
			memset (s->stamp, 0, sizeof (s->stamp));
			s->token = 1;
		}
		s->stamp[gcell] = s->token;
		s->sdist[gcell] = 0;
		queue[tail++] = gcell;

		while (head < tail)
		{
			c = queue[head++];
			for (d = 0; d < 4; d++)
			{
				int p = s->nbr[c][d ^ 1];
				int pc;

				if ((p < 0) || s->wall[p]) continue;
				if ((at[p] >= 0) && frozen[at[p]]) continue;
				pc = s->nbr[p][d ^ 1];
				if ((pc < 0) || s->wall[pc]) continue;
				if ((at[pc] >= 0) && frozen[at[pc]]) continue;
				if (s->stamp[p] == s->token) continue;
				s->stamp[p] = s->token;
				s->sdist[p] = s->sdist[c] + 1;
				queue[tail++] = p;
			}
		}

		for (i = 0; i < nmov; i++)
		{
			int cell = boxes[mov[i]];
			s->cost[i + 1][j + 1] =
				(s->stamp[cell] == s->token) ? s->sdist[cell] : COST_INF;
		}
	}
	for (i = nmov + 1; i <= n; i++)
		for (j = 1; j <= n; j++)
			s->cost[i][j] = 0;
	for (i = 1; i <= n; i++)
		for (j = ng + 1; j <= n; j++)
			s->cost[i][j] = 0;

	(void) s->cost[1][1]; /* n is 1 when there is one box */
	return hungarian (s, n);
}

static gboolean all_on_goal (const Solver *s, const uint16_t *boxes)
{
	int i;

	for (i = 0; i < s->nboxes; i++)
		if (!s->goal[boxes[i]]) return FALSE;
	return TRUE;
}

static uint64_t state_hash (const uint16_t *boxes, int n, int canon)
{
	uint64_t h = 1469598103934665603ULL;
	int i;

	for (i = 0; i < n; i++)
	{
		h ^= boxes[i];
		h *= 1099511628211ULL;
	}
	h ^= (uint64_t) canon;
	h *= 1099511628211ULL;
	return h;
}

static void rehash_table (Solver *s, uint32_t new_size)
{
	uint32_t i;

	free (s->table);
	s->table = calloc (new_size, sizeof (uint32_t));
	s->table_size = new_size;
	if (s->table == NULL) return;

	for (i = 0; i < s->node_count; i++)
	{
		const uint16_t *boxes = s->boxdata + (size_t) i * s->nboxes;
		uint64_t h = state_hash (boxes, s->nboxes, s->nodes[i].canon);
		uint32_t idx = (uint32_t) h & (new_size - 1);
		while (s->table[idx] != 0)
			idx = (idx + 1) & (new_size - 1);
		s->table[idx] = i + 1;
	}
}

/* Returns the existing node index, or -1 if the state is new. */
static int find_state (const Solver *s, const uint16_t *boxes, int canon,
	uint64_t h)
{
	uint32_t idx;

	if (s->table == NULL) return -1;
	idx = (uint32_t) h & (s->table_size - 1);
	while (s->table[idx] != 0)
	{
		uint32_t ni = s->table[idx] - 1;
		if ((s->nodes[ni].canon == canon) &&
				(memcmp (s->boxdata + (size_t) ni * s->nboxes,
					boxes, s->nboxes * sizeof (uint16_t)) == 0))
			return (int) ni;
		idx = (idx + 1) & (s->table_size - 1);
	}
	return -1;
}

static gboolean heap_less (const Solver *s, uint32_t a, uint32_t b)
{
	if (s->nodes[a].f != s->nodes[b].f)
		return s->nodes[a].f < s->nodes[b].f;
	return s->nodes[a].g > s->nodes[b].g;
}

static gboolean heap_push (Solver *s, uint32_t ni)
{
	uint32_t i;

	if (s->heap_size == s->heap_cap)
	{
		uint32_t new_cap = s->heap_cap ? s->heap_cap * 2 : 4096;
		uint32_t *new_heap = realloc (s->heap, new_cap * sizeof (uint32_t));
		if (new_heap == NULL) return FALSE;
		s->heap = new_heap;
		s->heap_cap = new_cap;
	}
	i = s->heap_size++;
	s->heap[i] = ni;
	while (i > 0)
	{
		uint32_t parent = (i - 1) / 2;
		if (!heap_less (s, s->heap[i], s->heap[parent])) break;
		{
			uint32_t tmp = s->heap[i];
			s->heap[i] = s->heap[parent];
			s->heap[parent] = tmp;
		}
		i = parent;
	}
	return TRUE;
}

static int heap_pop (Solver *s)
{
	uint32_t top, i;

	if (s->heap_size == 0) return -1;
	top = s->heap[0];
	s->heap_size--;
	if (s->heap_size > 0)
	{
		s->heap[0] = s->heap[s->heap_size];
		i = 0;
		while (1)
		{
			uint32_t left = i * 2 + 1, right = left + 1, smallest = i;

			if ((left < s->heap_size)
					&& heap_less (s, s->heap[left], s->heap[smallest]))
				smallest = left;
			if ((right < s->heap_size)
					&& heap_less (s, s->heap[right], s->heap[smallest]))
				smallest = right;
			if (smallest == i) break;
			{
				uint32_t tmp = s->heap[i];
				s->heap[i] = s->heap[smallest];
				s->heap[smallest] = tmp;
			}
			i = smallest;
		}
	}
	return (int) top;
}

static int add_node (Solver *s, int parent, int dir, int from, int player,
	int canon, int g, int h, const uint16_t *boxes, uint64_t hash)
{
	uint32_t ni;

	if (s->node_count >= s->max_nodes) return -1;
	if (s->node_count == s->node_cap)
	{
		uint32_t new_cap = s->node_cap ? s->node_cap * 2 : 4096;
		SolveNode *new_nodes;
		uint16_t *new_boxdata;

		if (new_cap > s->max_nodes) new_cap = s->max_nodes;
		new_nodes = realloc (s->nodes, new_cap * sizeof (SolveNode));
		if (new_nodes == NULL) return -1;
		s->nodes = new_nodes;
		new_boxdata = realloc (s->boxdata,
			(size_t) new_cap * s->nboxes * sizeof (uint16_t));
		if (new_boxdata == NULL) return -1;
		s->boxdata = new_boxdata;
		s->node_cap = new_cap;
	}

	if ((s->table == NULL) ||
			((s->node_count + 1) * 10 >= s->table_size * 7))
	{
		uint32_t new_size = s->table_size ? s->table_size * 2 : 4096;
		rehash_table (s, new_size);
		if (s->table == NULL) return -1;
	}

	ni = s->node_count++;
	s->nodes[ni].parent = parent;
	s->nodes[ni].player = player;
	s->nodes[ni].canon = canon;
	s->nodes[ni].push_from = from;
	s->nodes[ni].g = g;
	s->nodes[ni].h = h;
	s->nodes[ni].f = g + s->weight * h;
	s->nodes[ni].dir = dir;
	s->nodes[ni].pad = 0;
	memcpy (s->boxdata + (size_t) ni * s->nboxes, boxes,
		s->nboxes * sizeof (uint16_t));

	{
		uint32_t idx = (uint32_t) hash & (s->table_size - 1);
		while (s->table[idx] != 0)
			idx = (idx + 1) & (s->table_size - 1);
		s->table[idx] = ni + 1;
	}
	return (int) ni;
}

/* Find the worker path from start to goal, avoiding walls and boxes.
 * Returns the number of steps, or -1 if unreachable. dirs_out holds the
 * move directions from start to goal. */
static int worker_path (const Solver *s, const uint16_t *boxes, int start,
	int goal, uint8_t *dirs_out)
{
	int prev[N_CELLS];
	uint8_t prev_dir[N_CELLS];
	int queue[N_CELLS];
	int head = 0, tail = 0;
	int c, d, count, cur;
	uint8_t rev[N_CELLS];

	memset (prev, -1, sizeof (prev));
	if ((start < 0) || (goal < 0)) return -1;
	prev[start] = start;
	queue[tail++] = start;
	while (head < tail)
	{
		c = queue[head++];
		if (c == goal) break;
		for (d = 0; d < 4; d++)
		{
			int nb = s->nbr[c][d];
			if ((nb < 0) || s->wall[nb] || prev[nb] >= 0) continue;
			if (has_box (boxes, s->nboxes, nb)) continue;
			prev[nb] = c;
			prev_dir[nb] = d;
			queue[tail++] = nb;
		}
	}
	if (prev[goal] < 0) return -1;

	count = 0;
	cur = goal;
	while (cur != start)
	{
		rev[count++] = prev_dir[cur];
		cur = prev[cur];
	}
	for (d = 0; d < count; d++)
		dirs_out[d] = rev[count - 1 - d];
	return count;
}

/* Rebuild the full move sequence from the root to the solved node. */
static gboolean build_path (Solver *s, int solved_node, char *path,
	int max_path)
{
	int chain_len = 0, i, len = 0;
	int *chain;
	uint16_t boxes[MAX_BOXES];

	for (i = solved_node; s->nodes[i].parent >= 0; i = s->nodes[i].parent)
		chain_len++;
	if (chain_len == 0)
	{
		path[0] = 0;
		return TRUE;
	}

	chain = malloc (chain_len * sizeof (int));
	if (chain == NULL) return FALSE;
	i = solved_node;
	for (len = 0; len < chain_len; len++)
	{
		chain[len] = i;
		i = s->nodes[i].parent;
	}

	len = 0;
	for (i = chain_len - 1; i >= 0; i--)
	{
		int ni = chain[i];
		int parent = s->nodes[ni].parent;
		int dir = s->nodes[ni].dir;
		int from = s->nodes[ni].push_from;
		int behind = s->nbr[from][dir ^ 1];
		uint8_t walk[N_CELLS];
		int steps, k;

		memcpy (boxes, s->boxdata + (size_t) parent * s->nboxes,
			s->nboxes * sizeof (uint16_t));
		steps = worker_path (s, boxes, s->nodes[parent].player, behind, walk);
		if (steps < 0)
		{
			free (chain);
			return FALSE;
		}
		if (len + steps + 1 >= max_path)
		{
			free (chain);
			return FALSE;
		}
		for (k = 0; k < steps; k++)
			path[len++] = (char) (HIS_NOR + walk[k]);
		path[len++] = (char) (HIS_PUSH + dir);
	}
	path[len] = 0;
	free (chain);
	return TRUE;
}

static gint64 now_us (void)
{
	struct timespec ts;

	clock_gettime (CLOCK_MONOTONIC, &ts);
	return (gint64) ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static gboolean solve_attempt (tboard b, char *path, int max_path,
	int weight, uint32_t max_nodes, gint64 deadline)
{
	Solver s;
	unsigned long expanded = 0;
	uint16_t boxes[MAX_BOXES];
	uint16_t child_boxes[MAX_BOXES];
	int nboxes, player, root_canon, root_h, solved_node = -1;
	int result = 0;
	int i, d;
	int cur_ni;
	uint8_t reach[N_CELLS];
	uint8_t occ[N_CELLS];
	gboolean ok = FALSE;

	memset (&s, 0, sizeof (s));
	s.weight = weight;
	s.max_nodes = max_nodes;
	init_static (&s, b, boxes, &nboxes, &player);
	if ((nboxes > MAX_BOXES) || (s.ngoals > MAX_BOXES)) return FALSE;
	if (s.ngoals < nboxes) return FALSE;
	s.nboxes = nboxes;
	if (nboxes == 0)
	{
		path[0] = 0;
		return TRUE;
	}
	if (player < 0) return FALSE;
	sort_boxes (boxes, nboxes);
	compute_distances (&s);

	for (i = 0; i < nboxes; i++)
		if (!s.alive[boxes[i]]) return FALSE;
	root_h = evaluate_state (&s, boxes);
	if (root_h < 0) return FALSE;

	memset (occ, 0, N_CELLS);
	for (i = 0; i < nboxes; i++)
		occ[boxes[i]] = 1;
	root_canon = flood_run (&s, occ, player, reach);
	if (root_canon < 0) return FALSE;

	{
		SolveNode *new_nodes = realloc (s.nodes, 4096 * sizeof (SolveNode));
		uint16_t *new_boxdata = realloc (s.boxdata,
			4096 * (size_t) nboxes * sizeof (uint16_t));
		if (new_nodes) s.nodes = new_nodes;
		if (new_boxdata) s.boxdata = new_boxdata;
		if (!new_nodes || !new_boxdata)
		{
			free (s.nodes);
			free (s.boxdata);
			return FALSE;
		}
		s.node_cap = 4096;
	}

	{
		int root = add_node (&s, -1, 0, 0, player, root_canon, 0,
			root_h, boxes, state_hash (boxes, nboxes, root_canon));
		if (root < 0) goto done;
		if (!heap_push (&s, (uint32_t) root)) goto done;
	}

	while ((cur_ni = heap_pop (&s)) >= 0)
	{
		uint16_t cur_boxes[MAX_BOXES];
		expanded++;
		if (((expanded & 1023) == 0) &&
				(solve_cancel || (now_us () > deadline)))
			goto done;
		int cur_player = s.nodes[cur_ni].player;
		int cur_g = s.nodes[cur_ni].g;
		uint8_t cur_reach[N_CELLS];
		int j;

		memcpy (cur_boxes, s.boxdata + (size_t) cur_ni * nboxes,
			nboxes * sizeof (uint16_t));
		memset (occ, 0, N_CELLS);
		for (j = 0; j < nboxes; j++)
			occ[cur_boxes[j]] = 1;
		if (flood_run (&s, occ, cur_player, cur_reach) < 0) continue;

		for (j = 0; j < nboxes; j++)
		{
			int bcell = cur_boxes[j];
			for (d = 0; d < 4; d++)
			{
				int behind = s.nbr[bcell][d ^ 1];
				int target = s.nbr[bcell][d];
				int child_canon, child_h, new_node;
				uint64_t hash;

				if ((behind < 0) || (target < 0)) continue;
				if (!cur_reach[behind]) continue;
				if (s.wall[target] || !s.alive[target]) continue;
				if (occ[target]) continue;

				memcpy (child_boxes, cur_boxes,
					nboxes * sizeof (uint16_t));
				child_boxes[j] = target;
				sort_boxes (child_boxes, nboxes);

				occ[bcell] = 0;
				occ[target] = 1;
				child_canon = flood_run (&s, occ, bcell, NULL);
				occ[bcell] = 1;
				occ[target] = 0;
				if (child_canon < 0) continue;

				hash = state_hash (child_boxes, nboxes, child_canon);
				if (find_state (&s, child_boxes, child_canon, hash) >= 0)
					continue;

				if (all_on_goal (&s, child_boxes))
				{
					new_node = add_node (&s, cur_ni, d, bcell,
						bcell, child_canon, cur_g + 1, 0,
						child_boxes, hash);
					if (new_node >= 0)
					{
						solved_node = new_node;
						result = 1;
						goto done;
					}
					continue;
				}

				child_h = evaluate_state (&s, child_boxes);
				if (child_h < 0) continue;

				new_node = add_node (&s, cur_ni, d, bcell, bcell,
					child_canon, cur_g + 1, child_h,
					child_boxes, hash);
				if (new_node < 0) goto done;
				if (!heap_push (&s, (uint32_t) new_node)) goto done;
			}
		}
	}

done:
	if (result == 1)
		ok = build_path (&s, solved_node, path, max_path);

	free (s.nodes);
	free (s.boxdata);
	free (s.table);
	free (s.heap);
	return ok;
}

gboolean solve_level (tboard b, char *path, int max_path)
{
	static const struct
	{
		int weight;
		uint32_t max_nodes;
		gint64 time_us;
	} attempts[] = {
		{ 1, 250000, 1000000 },
		{ 50, 600000, 6000000 },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (attempts); i++)
	{
		gint64 deadline;

		if (solve_cancel) return FALSE;
		deadline = now_us () + attempts[i].time_us;
		if (solve_attempt (b, path, max_path, attempts[i].weight,
				attempts[i].max_nodes, deadline))
			return TRUE;
	}
	return FALSE;
}
