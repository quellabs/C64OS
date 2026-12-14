/*
 * A group's events, modal views and data: TGroup::handleEvent, execute,
 * execView, endModal, valid, shutDown and the data functions.
 */
#include "tvision/tvision.h"

/* An event on its way through a group. */
typedef struct {
    tv_group_t *g;
    tv_event_t *e;
} pass_t;

/**
 * Gives a view the event, if the group's phase and the view's options and
 * event mask say it gets it (doHandleEvent).
 *
 * @param p    the view, or NULL
 * @param arg  the pass_t
 */
static void pass_event(tv_view_t *p, void *arg) {
    const pass_t *pass = arg;
    tv_event_t   *e    = pass->e;
    if (!p
        || ((p->state & TV_SF_DISABLED)
            && (e->what & (TV_EV_MOUSE | TV_EV_KEYDOWN | TV_EV_COMMAND)))) {
        return;
    }
    if (pass->g->phase == TV_PH_PRE_PROCESS && !(p->options & TV_OF_PRE_PROCESS)) {
        return;
    }
    if (pass->g->phase == TV_PH_POST_PROCESS && !(p->options & TV_OF_POST_PROCESS)) {
        return;
    }
    if (e->what & p->event_mask) {
        tv_handle_event(p, e);
    }
}

/**
 * Whether a mouse event happened in a view.
 *
 * @param p    the view
 * @param arg  the event
 * @return     true if it did
 */
static bool has_mouse(tv_view_t *p, void *arg) {
    return tv_contains_mouse(p, arg);
}

/**
 * TGroup::handleEvent: keys and commands go to the views that pre-process,
 * the current view, and the views that post-process; mouse events to the
 * view under the mouse; broadcasts to all.
 *
 * @param v  the group
 * @param e  the event
 */
void tv_group_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_group_t *g    = (tv_group_t *)v;
    pass_t      pass = { g, e };
    tv_view_handle_event(v, e);

    if (e->what & (TV_EV_KEYDOWN | TV_EV_COMMAND)) {
        g->phase = TV_PH_PRE_PROCESS;
        tv_for_each(g, pass_event, &pass);
        g->phase = TV_PH_FOCUSED;
        pass_event(g->current, &pass);
        g->phase = TV_PH_POST_PROCESS;
        tv_for_each(g, pass_event, &pass);
    } else {
        g->phase = TV_PH_FOCUSED;
        if (e->what & TV_EV_MOUSE) {
            pass_event(tv_first_that(g, has_mouse, e), &pass);
        } else {
            tv_for_each(g, pass_event, &pass);
        }
    }
}

/**
 * Handles events until a view ends the group modally (tv_end_modal sets
 * its end state).
 *
 * @param g  the group
 */
static void run_events(tv_group_t *g) {
    do {
        tv_event_t e;
        tv_get_event(&g->view, &e);
        tv_handle_event(&g->view, &e);
    } while (g->end_state == 0);
}

/**
 * TGroup::execute: handles events until the group ends modally with a
 * command its views agree to.
 *
 * @param v  the group
 * @return   the command it ended with
 */
uint16_t tv_group_execute(tv_view_t *v) {
    tv_group_t *g = (tv_group_t *)v;
    do {
        g->end_state = 0;
        run_events(g);
    } while (!tv_valid(v, g->end_state));
    return g->end_state;
}

/**
 * TGroup::endModal: ends this group if it is the modal one.
 *
 * @param v        the group
 * @param command  what execute gives back
 */
void tv_group_end_modal(tv_view_t *v, uint16_t command) {
    if (v->state & TV_SF_MODAL) {
        ((tv_group_t *)v)->end_state = command;
    } else {
        tv_view_end_modal(v, command);
    }
}

/**
 * Runs a view modally in a group until it ends (TGroup::execView): it gets
 * the events, and the commands enabled before come back after.
 *
 * @param g  the group
 * @param p  the view; one not in a group is put into this one meanwhile
 * @return   the command it ended with; TV_CM_CANCEL for NULL
 */
uint16_t tv_exec_view(tv_group_t *g, tv_view_t *p) {
    if (!p) {
        return TV_CM_CANCEL;
    }
    uint16_t          options  = p->options;
    const tv_group_t *owner    = p->owner;
    tv_view_t        *top      = tv_the_top_view;
    tv_view_t        *current  = g->current;
    tv_command_set_t  commands = tv_get_commands();

    /* The view becomes the modal one, and the group's current. */
    tv_the_top_view = p;
    p->options &= (uint16_t)~TV_OF_SELECTABLE;
    tv_set_state(p, TV_SF_MODAL, true);
    tv_set_current(g, p, TV_SELECT_ENTER);
    if (!owner) {
        tv_insert(g, p);
    }

    uint16_t result = tv_execute(p);

    /* Everything back as it was. */
    if (!owner) {
        tv_remove(g, p);
    }
    tv_set_current(g, current, TV_SELECT_LEAVE);
    tv_set_state(p, TV_SF_MODAL, false);
    p->options      = options;
    tv_the_top_view = top;
    tv_set_commands(&commands);
    return result;
}

/**
 * Whether a view refuses a command.
 *
 * @param p    the view
 * @param arg  the command (uint16_t)
 * @return     true if it does
 */
static bool refuses(tv_view_t *p, void *arg) {
    return !tv_valid(p, *(const uint16_t *)arg);
}

/**
 * TGroup::valid: letting the focus go asks the current view; any other
 * command asks all views.
 *
 * @param v        the group
 * @param command  the command
 * @return         true if they agree
 */
bool tv_group_valid(tv_view_t *v, uint16_t command) {
    tv_group_t *g = (tv_group_t *)v;
    if (command == TV_CM_RELEASED_FOCUS) {
        tv_view_t *c = g->current;
        return !c || !(c->options & TV_OF_VALIDATE) || tv_valid(c, command);
    }
    return tv_first_that(g, refuses, &command) == NULL;
}

/**
 * TGroup::shutDown: destroys the group's views.
 *
 * @param v  the group
 */
void tv_group_shutdown(tv_view_t *v) {
    tv_group_t *g = (tv_group_t *)v;
    g->current    = NULL;
    while (g->last) {
        tv_destroy(g->last);
    }
}

/**
 * TGroup::dataSize: its views' data, one after the other.
 *
 * @param v  the group
 * @return   the size
 */
size_t tv_group_data_size(tv_view_t *v) {
    tv_group_t *g    = (tv_group_t *)v;
    size_t      size = 0;
    for (tv_view_t *p = g->last; p; p = p == tv_first(g) ? NULL : tv_prev(p)) {
        size += tv_data_size(p);
    }
    return size;
}

/**
 * TGroup::getData: copies its views' data out, in the order they were put
 * in.
 *
 * @param v    the group
 * @param rec  where to
 */
void tv_group_get_data(tv_view_t *v, void *rec) {
    tv_group_t *g  = (tv_group_t *)v;
    uint8_t    *at = rec;
    for (tv_view_t *p = g->last; p; p = p == tv_first(g) ? NULL : tv_prev(p)) {
        tv_get_data(p, at);
        at += tv_data_size(p);
    }
}

/**
 * TGroup::setData: sets its views' data, in the order they were put in.
 *
 * @param v    the group
 * @param rec  where from
 */
void tv_group_set_data(tv_view_t *v, const void *rec) {
    tv_group_t    *g  = (tv_group_t *)v;
    const uint8_t *at = rec;
    for (tv_view_t *p = g->last; p; p = p == tv_first(g) ? NULL : tv_prev(p)) {
        tv_set_data(p, at);
        at += tv_data_size(p);
    }
}
