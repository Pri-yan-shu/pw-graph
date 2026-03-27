#include <getopt.h>
#include <ncurses.h>
#include <pipewire/pipewire.h>
#include <spa/utils/result.h>

#include "pipewire/array.h"
#include "pipewire/main-loop.h"
#include "spa/utils/defs.h"
#include "spa/utils/hook.h"
#include "spa/utils/list.h"

#define DEFAULT_AUDIO_TYPE "32 bit float mono audio"
#define DEFAULT_MIDI_TYPE "8 bit raw midi"
#define DEFAULT_MIDI2_TYPE "32 bit raw UMP"
#define DEFAULT_VIDEO_TYPE "32 bit float RGBA video"

#define ACTIVE_TAB(data) &data->tabs[data->tab_index]

#define NUM_TABS 4

#define LOG(x, ...)                                                            \
    fprintf(stderr, "%s:%d:%s:" x "\n", __FILE__, __LINE__, __func__,          \
            ##__VA_ARGS__)

uint do_print = 0;

#define MAX_NAME 128

enum node_type { audio, video, midi, invalid };

struct node {
    struct pw_array in_ports;
    struct pw_array out_ports;
    int id;
    char name[MAX_NAME + 1];
};

enum port_flags { terminal, monitor, physical, control };

struct port {
    struct spa_list links;
    uint32_t id;
    char name[MAX_NAME + 1];
};

struct link {
    struct spa_list in_port;
    struct spa_list out_port;
    uint32_t id;
};

struct view {
    uint16_t selection;
    uint16_t scroll;
};

struct tab {
    struct pw_array nodes;
    struct view x[2];
    struct view y[2];
    enum selection_type { node, port } sel_type;
    const char *name;
};

struct data {
    struct pw_main_loop *loop;
    struct pw_context *context;

    struct pw_core *core;
    struct spa_hook core_listener;

    struct pw_registry *registry;
    struct spa_hook registry_listener;

    struct tab tabs[NUM_TABS];
    uint tab_index;

    struct spa_list pending;

    struct pw_proxy *link_factory;

    int pending_seq;
    int last_seq;
    int last_res;
    int error;
    int pending_refresh;

    bool do_print;

    uint32_t num_in_ports;
    uint32_t num_out_ports;

    WINDOW *win;
};

static void terminal_start(void) {
    initscr();
    cbreak();
    noecho();
    refresh();
}

static void terminal_stop(void) { endwin(); }

static int ports_connected(struct port *p1, struct port *p2) {
    struct link *l1;
    struct link *l2;

    spa_list_for_each(l1, &p1->links, out_port) {
        spa_list_for_each(l2, &p2->links, in_port) {
            if (l1 == l2)
                return 1;
        }
    }

    return 0;
}

// void print_nodes(struct spa_list *list) {
//     struct node *n;

//     fprintf(stderr, "nodes: ");

//     spa_list_for_each(n, list, link) {
//         fprintf(stderr, "%d ", n->id);
//     }
//     fprintf(stderr, "\n");
// }

static char *nodes_connected(struct node *out_node, struct node *in_node) {
    return "XX";
}

static uint8_t get_in_nodes(struct pw_array *nodes, uint16_t *in_nodes) {
    uint8_t count = 0;
    for (int i = 0; i < pw_array_get_len(nodes, struct node) ; i++) {
        struct node *node = pw_array_get_unchecked(nodes, i, struct node) ;
        if (node->in_ports.size == 0)
            continue;
        in_nodes[count] = i;
        count++;
    }
    return count;
}

static uint8_t get_out_nodes(struct pw_array *nodes, uint16_t *out_nodes) {
    uint8_t count = 0;
    for (int i = 0; i < pw_array_get_len(nodes, struct node) ; i++) {
        struct node *node = pw_array_get_unchecked(nodes, i, struct node) ;
        if (node->out_ports.size == 0)
            continue;
        out_nodes[count] = i;
        count++;
    }
    return count;
}

static void draw_nodes(struct data *data) {
    struct tab *t = ACTIVE_TAB(data);
    uint16_t indent = pw_array_get_len(&t->nodes, struct node);
    uint16_t y = 1;
    uint16_t skip_y = t->y[t->sel_type].scroll;
    uint16_t skip_x = t->x[t->sel_type].scroll;

    bool draw_ports = t->sel_type == port;

    uint16_t in_nodes[256];
    uint16_t out_nodes[256];

    uint8_t num_in_nodes = get_in_nodes(&t->nodes, in_nodes);
    num_in_nodes = SPA_MIN(num_in_nodes, LINES / 2 + skip_x);

    uint8_t num_out_nodes = get_out_nodes(&t->nodes, out_nodes);
    num_out_nodes = SPA_MIN(LINES/2, pw_array_get_len(&t->nodes, struct node));

    for (int i = 0; i < num_out_nodes; i++) {
        struct node *out_node = pw_array_get_unchecked(&t->nodes, out_nodes[i], struct node); 
        if (out_node->out_ports.size == 0 || skip_y-- > 0)
            continue;

        move(y, 0);

        for (int x = skip_x; x < num_in_nodes; x++) {
            struct node *in_node = pw_array_get_unchecked(&t->nodes, x, struct node) ;
            printw("%s", nodes_connected(out_node, in_node)); 
        }

        bool selected = y - 1 == t->y[t->sel_type].selection;

        if (selected)
            attron(A_REVERSE); 
        printw("%s", out_node->name); 
        if (selected)
            attroff(A_REVERSE); 

        y++;
    }

    skip_x = t->x[t->sel_type].scroll;
    for (int i = num_in_nodes - 1; i >= skip_x; i--) {
        struct node *in_node = pw_array_get_unchecked(&t->nodes, in_nodes[i], struct node); 
        move(y, 0);

        bool selected = y == t->y[t->sel_type].selection;

        if (selected)
            attron(A_REVERSE); 
        printw("%s", in_node->name); 
        if (selected)
            attroff(A_REVERSE); 
        y++;
    }
}

static void draw_ports(struct data *data) {
    struct node *n, *inner_n;
    struct port *p;
    struct tab *t = ACTIVE_TAB(data);
    uint16_t y = 0;

    pw_array_for_each(n, &t->nodes) {
        pw_array_for_each(p, &n->in_ports) {
        }
        printw("%s", p->name); 
    }
}

static void draw(struct data *data) {
    struct node *n, *inner_n;
    struct port *p, *inner_p;
    struct tab *t = ACTIVE_TAB(data);
    WINDOW *win = data->win;

    uint16_t indent = 0;
    uint16_t y = 0;
    uint16_t x_sel_start = 0, x_sel_end = 0, y_sel_start = 0, y_sel_end = 0;
    bool x_revving = false, y_revving = false, revving = false;

    clear();

    pw_array_for_each(n, &t->nodes) {
        indent += pw_array_get_len(&n->in_ports, struct port);
    }

    // spa_list_for_each(n, &t->nodes, link) {
    //     spa_list_for_each(p, &n->in_ports, link) {
    //         indent++;
    //     }
    // }

    attron(A_REVERSE);
    for (int i = 0; i < NUM_TABS; i++) {
        if (data->tab_index == i)
            attroff(A_REVERSE);
        printw(" %s ", data->tabs[i].name);
        if (data->tab_index == i)
            attron(A_REVERSE);
    }
    attroff(A_REVERSE);
    printw("\n");

    switch (t->sel_type) {
    case node:
        draw_nodes(data);
        break;
    case port:
        draw_ports(data);
        break;
    }

    // spa_list_for_each(n, &t->nodes, link) {
    //     REV(node, y, spa_list_for_each(p, &n->out_ports, link) {
    //         mvwprintw(win, ++y, 0, "");
    //         REV(port, y, spa_list_for_each(inner_n, &t->nodes, link) {
    //             REV(node, x, spa_list_for_each(inner_p, &inner_n->in_ports,
    //             link) {
    //                 REV(port, x,
    //                     uint connected = ports_connected(p, inner_p);
    //                     if (y_revving && x_revving) {
    //                         // if (!revving) {
    //                         	wattron(win, A_REVERSE);
    //                         	// revving = true;
    //                         // }
    //                     } else {
    //                     // if (revving) {
    //                     	wattroff(win, A_REVERSE);
    //                     	// revving = false;
    //                     // }
    //                     }
    //                     wprintw(data->win, connected ? "" : "  ");
    //                 );
    //             });
    //         }
    //         if (y_revving) {
    //             // if (!revving) {
    //             	wattron(win, A_REVERSE);
    //             	// revving = true;
    //            // }
    //         } else {
    //             // if (revving) {
    //             	wattroff(win, A_REVERSE);
    //             	// revving = false;
    //             // }
    //         }
    //         wprintw(data->win, "%d:%s:%s\n", n->id, n->name, p->name);
    //         );
    //     });
    // }

    // spa_list_for_each_reverse(n, &t->nodes, link) {
    //     REVREV(node, x, spa_list_for_each_reverse(p, &n->in_ports, link) {
    //         REVREV(port, x,
    //             mvwprintw(win, ++y, 0, "");
    //             indent--;
    //             if (x_revving) {
    //             	wattron(win, A_REVERSE);
    //             } else {
    //             	wattroff(win, A_REVERSE);
    //             }
    //             for (int i = 0; i < indent; i++)
    //                 wprintw(data->win, "  ");
    //             wprintw(data->win, "%d %s:%s\n" , n->id, n->name, p->name);
    //         );
    //     });
    // }

    refresh();
}

static int connect(void *_data, struct port *out, struct port *in) {
    struct data *data = _data;
    struct spa_dict_item items[4];
    struct pw_properties *prop = pw_properties_new(
        PW_KEY_LINK_OUTPUT_PORT, out->id, PW_KEY_LINK_INPUT_PORT, in->id, NULL);
    struct link *link = malloc(sizeof(struct link));

    struct pw_proxy *proxy =
        pw_core_create_object(data->core, "link", PW_TYPE_INTERFACE_Link,
                              PW_VERSION_LINK, &prop->dict, 0);
    if (!proxy) {
        free(link);
        return -errno;
    }

    spa_list_append(&in->links, &link->in_port);
    spa_list_append(&out->links, &link->out_port);

    return 0;
}

static int disconnect(void *_data, uint32_t id) {
    struct data *data = _data;
    return pw_registry_destroy(data->registry, id);
}

static int toggle_connected(void *_data, struct port *out, struct port *in) {
    return 0;
}

static void toggle_link(void *data) {}

static void do_handle_io(void *data, int fd, uint32_t mask) {
    struct data *d = data;
    struct tab *t = ACTIVE_TAB(d);
    struct view *x = &t->x[t->sel_type];
    struct view *y = &t->y[t->sel_type];

    if (mask & SPA_IO_IN) {
        int ch = getch();

        switch (ch) {
        case 'q':
            pw_main_loop_quit(d->loop);
            break;
        case 'n':
            switch (t->sel_type) {
            case node:
                t->sel_type = port;
            case port:
                t->sel_type = node;
                break;
            };
        case 'a':
            x->selection = SPA_MAX(x->selection - 1, 0);
            break;
        case 'r':
            y->selection = SPA_MAX(y->selection + 1, 0);
            break;
        case 's':
            y->selection = SPA_MAX(y->selection - 1, 0);
            break;
        case 't':
            x->selection = SPA_MIN(x->selection + 1, 0);
            break;
        case 'e':
            d->tab_index = (d->tab_index + 1) % NUM_TABS;
        case ' ':
            toggle_link(data);
        default:
            break;
        }
        draw(d);
    }
}

static void set_node_name(struct node *n, const char *name) {
    if (name)
        snprintf(n->name, sizeof(n->name), "%s", name);
    else
        snprintf(n->name, sizeof(n->name), "%u", n->id);
}

static void set_port_name(struct port *p, const char *name) {
    if (name)
        snprintf(p->name, sizeof(p->name), "%s", name);
    else
        snprintf(p->name, sizeof(p->name), "%u", p->id);
}

struct node *get_node_by_id(struct data *data, uint id) {
    struct node *node;
    for (int i = 0; i < NUM_TABS; i++) {
        // spa_list_for_each(node, &data->tabs[i].nodes, link) {
        pw_array_for_each(node, &data->tabs[i].nodes) {
            if (node->id == id)
                return node;
        }
    }
    return NULL;
}

struct port *get_port_by_id(struct data *data, uint id) {
    for (int i = 0; i < NUM_TABS; i++) {
        struct node *node;
        struct port *port;
        // spa_list_for_each(node, &data->tabs[i].nodes, link) {
        // spa_list_for_each(port, &node->in_ports, link) {
        pw_array_for_each(node, &data->tabs[i].nodes) {
            pw_array_for_each(port, &node->in_ports) {
                if (port->id == id)
                    return port;
            }
            pw_array_for_each(port, &node->out_ports) {
                if (port->id == id)
                    return port;
            }
        }
    }
    return NULL;
}

struct link *get_link_by_id(struct data *data, uint id) {
    struct node *node;
    struct port *port;
    struct link *link;
    for (int i = 0; i < NUM_TABS; i++) {
        // spa_list_for_each(node, &data->tabs[i].nodes, link) {
        //     spa_list_for_each(port, &node->in_ports, link) {
        pw_array_for_each(node, &data->tabs[i].nodes) {
            pw_array_for_each(port, &node->in_ports) {
                spa_list_for_each(link, &port->links, in_port) {
                    if (link->id == id)
                        return link;
                }
            }

            // spa_list_for_each(port, &node->out_ports, link) {
            pw_array_for_each(port, &node->out_ports) {
                spa_list_for_each(link, &port->links, out_port) {
                    if (link->id == id)
                        return link;
                }
            }
        }
    }
    return NULL;
}

void create_node(struct pw_array *array, uint32_t id, const char *name) {
    struct node *node = pw_array_add(array, sizeof(struct node));
    if (node == NULL) {
        fprintf(stderr, "%s:%d:%s: NODE_CREATION_FAILED\n", __FILE__, __LINE__,
                __func__);
    }

    node->id = id;
    node->in_ports =
        PW_ARRAY_INIT(sizeof(struct port) *
                      4); // heap-use-after-free crash if pw_array resizes
    node->out_ports = PW_ARRAY_INIT(sizeof(struct port) * 4);
    set_node_name(node, name);
}

void create_port(struct pw_array *array, uint32_t id, const char *port_name) {
    struct port *port = pw_array_add(array, sizeof(struct port));
    port->id = id;
    set_port_name(port, port_name);
    spa_list_init(&port->links);
}

void create_link(struct data *data, uint32_t id, uint out_port, uint in_port) {
    struct link *link = malloc(sizeof(struct link));
    link->id = id;
    spa_list_append(&get_port_by_id(data, in_port)->links, &link->in_port);
    spa_list_append(&get_port_by_id(data, out_port)->links, &link->out_port);
}

void destroy_link(struct link *link) {
    // LOG("destroy_link");

    // if (spa_list_is_initialized(&link->in_port))
    //     spa_list_remove(&link->in_port);

    // if (spa_list_is_initialized(&link->out_port))
    //     spa_list_remove(&link->out_port);

    free(link);
}

void destroy_port(struct port *port) {
    struct link *link;

    // LOG("destroy_port");
    spa_list_consume(link, &port->links, in_port) {
        spa_list_remove(&link->in_port);
        spa_list_remove(&link->out_port);
        destroy_link(link);
    }

    // LOG("removing out_ports");
    spa_list_consume(link, &port->links, out_port) {
        spa_list_remove(&link->in_port);
        spa_list_remove(&link->out_port);
        destroy_link(link);
    }

    // spa_list_remove(&port->link);
    // free(port);
}

void destroy_node(struct node *node) {
    struct port *port;
    // LOG("destroying node");
    pw_array_for_each(port, &node->in_ports) {
        destroy_port(port);
    }
    pw_array_clear(&node->in_ports);

    pw_array_for_each(port, &node->out_ports) {
        destroy_port(port);
    }
    pw_array_clear(&node->out_ports);

}

static const char *find_node_name(const struct spa_dict *props) {
    static const char *const name_keys[] = {
        PW_KEY_NODE_NAME,
        PW_KEY_NODE_DESCRIPTION,
        PW_KEY_APP_NAME,
        PW_KEY_MEDIA_NAME,
    };

    SPA_FOR_EACH_ELEMENT_VAR(name_keys, key) {
        const char *name = spa_dict_lookup(props, *key);
        if (name)
            return name;
    }

    return NULL;
}

static void registry_event_global(void *data, uint32_t id, uint32_t permissions,
                                  const char *type, uint32_t version,
                                  const struct spa_dict *props) {
    struct data *d = data;
    struct tab *tab = ACTIVE_TAB(d);
    if (strcmp(type, PW_TYPE_INTERFACE_Node) == 0) {
        // fprintf(stderr, "object: id:%u type:%s/%d\n", id, type, version);

        enum node_type typ = invalid;

        const char *media_class = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
        if (media_class != NULL) {
            if (strstr(media_class, "Audio"))
                typ = audio;
            else if (strstr(media_class, "Video"))
                typ = video;
            else if (strstr(media_class, "Midi"))
                typ = midi;
        }

        const char *media_type = spa_dict_lookup(props, PW_KEY_MEDIA_TYPE);
        if (typ == invalid && media_type) {
            if (strstr(media_type, "Audio"))
                typ = audio;
            else if (strstr(media_type, "Video"))
                typ = video;
            else if (strstr(media_type, "Midi"))
                typ = midi;
        }

        const char *name = find_node_name(props);
        create_node(&d->tabs[typ].nodes, id, name);
        fprintf(stderr, "%s:%d:%s: appending node: %d\n", __FILE__, __LINE__,
                __func__, id);
        // spa_list_append(&d->tabs[typ].nodes, &node->link);
        // print_nodes(&d->tabs[typ].nodes);
    } else if (strcmp(type, PW_TYPE_INTERFACE_Port) == 0) {
        // fprintf(stdout, "object: id:%u type:%s/%d\n", id, type, version);
        // TODO: CHECK THE ENUM AND MODE SETTINGS
        const char *str = spa_dict_lookup(props, PW_KEY_NODE_ID);
        const uint node_id = (str ? atoi(str) : 0);

        const char *port_name = spa_dict_lookup(props, PW_KEY_PORT_ALIAS);
        if (port_name == NULL)
            port_name = spa_dict_lookup(props, PW_KEY_PORT_NAME);
        if (port_name == NULL)
            port_name = "port";

        struct node *n = get_node_by_id(d, node_id);
        if (!n) {
            LOG("port %d has no node of id %d", id, node_id);
            return;
        }

        const char *dir = spa_dict_lookup(props, PW_KEY_PORT_DIRECTION);
        if (!dir)
            return;

        if (strcmp(dir, "in") == 0) {
            create_port(&n->in_ports, id, port_name);
            // spa_list_append(&n->in_ports, &port->link);
        } else if (strcmp(dir, "out") == 0) {
            create_port(&n->out_ports, id, port_name);
            // spa_list_append(&n->out_ports, &port->link);
        }

        // draw(d);

    } else if (strcmp(type, PW_TYPE_INTERFACE_Link) == 0) {
        // fprintf(stdout, "object: id:%u type:%s/%d\n", id, type, version);
        const char *str = spa_dict_lookup(props, PW_KEY_LINK_OUTPUT_PORT);
        if (!str)
            return;
        const int out_port = pw_properties_parse_int(str);
        str = spa_dict_lookup(props, PW_KEY_LINK_INPUT_PORT);
        if (!str)
            return;
        const int in_port = pw_properties_parse_int(str);

        create_link(d, id, out_port, in_port);
        // draw(d);
    } else if (spa_streq(type, PW_TYPE_INTERFACE_Factory)) {
        const char *name = spa_dict_lookup(props, PW_KEY_FACTORY_NAME);
        if (spa_streq(name, "link")) {
            struct pw_proxy *proxy =
                pw_registry_bind(d->registry, id, PW_TYPE_INTERFACE_Factory,
                                 PW_VERSION_FACTORY, 0);
            if (!proxy)
                return;
            d->link_factory = proxy;
        }
    }
}

static void registry_event_global_remove(void *d, unsigned int id) {
    void *item;

    if ((item = get_node_by_id(d, id)) != NULL) {
        destroy_node(item);
        // draw(d);
    } else if ((item = get_port_by_id(d, id)) != NULL) {
        destroy_port(item);
        // draw(d);
    } else if ((item = get_link_by_id(d, id)) != NULL) {
        destroy_link(item);
        // draw(d);
    }
}

static const struct pw_registry_events registry_events = {
    PW_VERSION_REGISTRY_EVENTS,
    .global = registry_event_global,
    .global_remove = registry_event_global_remove,
};

static void on_core_done(void *graph_data, uint32_t id, int seq) {
    // LOG("on_core_done");
    // struct data *data = graph_data;
    // struct proxy *p, *q;
    // spa_list_for_each_safe(p, q, &data->pending, pending_link) {
    //     if (p->pending_seq == seq)
    //         remove_pending(p);
    // }

    // // if (id == PW_ID_CORE) {
    // // 	data->last_seq = seq;
    // // 	if (data->pending_seq == seq)
    // // 		pw_thread_loop_signal(data->loop, false);
    // // }
}

static void on_core_error(void *_data, uint32_t id, int seq, int res,
                          const char *message) {
    struct data *data = _data;

    if (id == PW_ID_CORE) {
        switch (res) {
        // case -EPIPE:
        // pw_main_loop_quit(data->loop);
        // break;
        default:
            pw_log_error("error id:%u seq:%d res:%d (%s): %s", id, seq, res,
                         spa_strerror(res), message);
            break;
        }
    } else {
        pw_log_info("error id:%u seq:%d res:%d (%s): %s", id, seq, res,
                    spa_strerror(res), message);
    }
}

const struct pw_core_events core_events = {
    .version = PW_VERSION_CORE_EVENTS,
    .done = on_core_done,
    .error = on_core_error,
};

int die(const char *error) {
    pw_deinit();
    fprintf(stderr, "%s\n", error);
    return 1;
}

static void do_quit(void *data, int signal_number) {
    struct data *d = data;
    LOG("quitting %d", signal_number);
    pw_main_loop_quit(d->loop);
}

int main(int argc, char *argv[]) {
    struct data data;
    static struct option long_options[] = {
        {"add", required_argument, 0, 0},
        {"append", no_argument, 0, 0},
        {"delete", required_argument, 0, 0},
        {"verbose", no_argument, 0, 0},
        {"create", required_argument, 0, 'c'},
        {"file", required_argument, 0, 0},
        {0, 0, 0, 0}};

    const char *names[] = {"AUDIO", "VIDEO", "MIDI", "INVALID"};

    for (int i = 0; i < NUM_TABS; i++) {
        data.tabs[i] = (struct tab){
            .x = {0},
            .y = {0},
            .sel_type = node,
            // .nodes = SPA_LIST_INIT(&data.tabs[i].nodes),
            .nodes = PW_ARRAY_INIT(sizeof(struct node) * 8),
            .name = names[i],
        };
    }

    int opt, optind = 0;
    while ((opt = getopt_long(argc, argv, "pw:", long_options, &optind)) !=
           -1) {
        switch (opt) {
        case 'p':
            do_print = true;
            break;
        case 'w':
            break;
        }
    }

    setlocale(LC_ALL, "");
    pw_init(&argc, &argv);

    data.loop = pw_main_loop_new(NULL);
    struct pw_loop *loop = pw_main_loop_get_loop(data.loop);

    pw_loop_add_signal(loop, SIGINT, do_quit, &data);
    pw_loop_add_signal(loop, SIGTERM, do_quit, &data);

    data.context = pw_context_new(loop, NULL, 0);

    pw_loop_add_io(loop, fileno(stdin), SPA_IO_IN, false, do_handle_io, &data);

    data.core = pw_context_connect(data.context, NULL, 0);

    data.registry = pw_core_get_registry(data.core, PW_VERSION_REGISTRY, 0);

    // if (d->tabs[A])
    data.tab_index = 0;

    spa_zero(data.registry_listener);
    pw_registry_add_listener(data.registry, &data.registry_listener,
                             &registry_events, &data);

    // terminal_start();
    data.win = newwin(LINES, COLS, 0, 0);

    pw_main_loop_run(data.loop);

    terminal_stop();

    struct node *node;
    // LOG("removing nodes");

    for (int i = 0; i < NUM_TABS; i++) {
        // spa_list_consume(node, &data.tabs[i].nodes, link) {
        pw_array_for_each(node, &data.tabs[i].nodes) {
            // spa_list_remove(&node->link);
            destroy_node(node);
        }
        pw_array_clear(&data.tabs[i].nodes);
    }

    // LOG("removed nodes");

    spa_hook_remove(&data.registry_listener);
    pw_proxy_destroy((struct pw_proxy *)data.registry);
    pw_core_disconnect(data.core);
    pw_context_destroy(data.context);
    pw_main_loop_destroy(data.loop);
    pw_deinit();

    return 0;
}

