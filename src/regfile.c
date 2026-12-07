/* regfile.c — Region list management and DS9 .reg files. */
#include "brewer.h"

/* -------------------------------------------------------------------------
 * DS9 Region management & .reg file I/O
 * ------------------------------------------------------------------------- */
void add_region(Frame *f, DS9Region reg) {
    if (f->num_regions >= f->cap_regions) {
        int new_cap = f->cap_regions == 0 ? 16 : f->cap_regions * 2;
        DS9Region *nr = realloc(f->regions, (size_t)new_cap * sizeof(DS9Region));
        if (!nr) return;
        f->regions = nr;
        f->cap_regions = new_cap;
    }
    if (reg.name[0] == '\0') {
        const char *prefix = reg.type == REG_CIRCLE ? "Circle" :
                             reg.type == REG_ELLIPSE ? "Ellipse" :
                             reg.type == REG_RECT ? "Box" :
                             reg.type == REG_ANNULUS ? "Annulus" :
                             reg.type == REG_LINE ? "Line" : "Polygon";
        snprintf(reg.name, sizeof(reg.name), "%s_%d", prefix, f->num_regions + 1);
    }
    region_prepare(&reg);
    f->regions[f->num_regions++] = reg;
    f->selected_region = f->num_regions - 1;
    if (!f->batch_regions) {
        recalc_fluxes(f);
        gtk_widget_queue_draw(f->area);
    }
}

void clear_regions(Frame *f) {
    for (int i = 0; i < f->num_regions; i++) {
        free(f->regions[i].poly_x);
        free(f->regions[i].poly_y);
    }
    f->num_regions = 0;
    f->selected_region = -1;
}

static double parse_ds9_coord_deg(const char *tok, bool is_ra) {
    if (strchr(tok, ':')) {
        int a = 0, b = 0;
        double c = 0.0;
        char sign = '+';
        const char *p = tok;
        while (isspace((unsigned char)*p)) p++;
        if (*p == '-' || *p == '+') { sign = *p; p++; }
        sscanf(p, "%d:%d:%lf", &a, &b, &c);
        double deg = (double)abs(a) + (double)b / 60.0 + c / 3600.0;
        if (is_ra) deg *= 15.0;
        if (sign == '-') deg = -deg;
        return deg;
    }
    return g_ascii_strtod(tok, NULL);
}

static double parse_ds9_angle_pix(const Frame *f, const char *tok, bool is_sky) {
    char *endp = NULL;
    double val = g_ascii_strtod(tok, &endp);
    if (!is_sky) return val;
    double deg = val;
    if (endp && *endp == '"') deg = val / 3600.0;
    else if (endp && *endp == '\'') deg = val / 60.0;
    double pix_scale_deg = pixel_scale_arcsec(&f->img) / 3600.0;
    return pix_scale_deg > 0.0 ? (deg / pix_scale_deg) : val;
}

static void parse_center(const Frame *f, char **args, bool is_sky, double *cx, double *cy) {
    if (is_sky && f->img.has_wcs) {
        world_to_pix(&f->img, parse_ds9_coord_deg(args[0], true),
                     parse_ds9_coord_deg(args[1], false), cx, cy);
    } else {
        *cx = g_ascii_strtod(args[0], NULL) - 1.0;
        *cy = g_ascii_strtod(args[1], NULL) - 1.0;
    }
}

void load_ds9_file(Frame *f, const char *filepath) {
    AppState *app = f->app;
    FILE *fp = fopen(filepath, "r");
    if (!fp) {
        show_alert(GTK_WINDOW(app->window), "Cannot open region file", filepath);
        return;
    }

    char line[4096];
    bool is_sky = false;
    f->batch_regions = true;

    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (*p == '\0' || *p == '#' || strncmp(p, "global", 6) == 0) continue;

        /* Coordinate-system tokens, possibly inline: "fk5;circle(...)" */
        for (;;) {
            static const struct { const char *tok; bool sky; } systems[] = {
                {"fk5", true}, {"icrs", true}, {"j2000", true}, {"image", false}, {"physical", false},
            };
            bool matched = false;
            for (size_t s = 0; s < G_N_ELEMENTS(systems); s++) {
                size_t L = strlen(systems[s].tok);
                if (strncmp(p, systems[s].tok, L) == 0 &&
                    (p[L] == ';' || p[L] == '\0' || isspace((unsigned char)p[L]))) {
                    is_sky = systems[s].sky;
                    p += L;
                    while (*p == ';' || isspace((unsigned char)*p)) p++;
                    matched = true;
                    break;
                }
            }
            if (!matched) break;
        }
        if (*p == '\0') continue;

        RegionRole role = strstr(p, "background") ? ROLE_BACKGROUND : ROLE_SOURCE;
        LineStyle rst = {0};
        char *hash = strchr(p, '#');
        if (hash) {
            ds9_parse_style(hash + 1, &rst);
            /* Brewer's own default tags are not custom colours */
            double dr, dg, db;
            region_default_rgb(role, false, &dr, &dg, &db);
            if (rst.has_color && ((role == ROLE_SOURCE && strstr(hash, "color=green")) ||
                                  (role == ROLE_BACKGROUND && strstr(hash, "color=red"))))
                rst.has_color = false;
            if (rst.width > 0 && fabs(rst.width - 2.0) < 1e-9 && !strstr(hash, "width=")) rst.width = 0;
        }

        char *lp = strchr(p, '(');
        char *rp = lp ? strchr(lp, ')') : NULL;
        if (!lp || !rp) continue;
        *lp = '\0';
        *rp = '\0';

        char shape[32];
        snprintf(shape, sizeof(shape), "%.31s", p);
        g_strstrip(shape);

        char *args[128];
        int nargs = 0;
        char *tok = strtok(lp + 1, ",");
        while (tok && nargs < 128) {
            g_strstrip(tok);
            args[nargs++] = tok;
            tok = strtok(NULL, ",");
        }

        DS9Region reg;
        memset(&reg, 0, sizeof(reg));
        reg.role = role;
        reg.style = rst;

        if (strcmp(shape, "circle") == 0 && nargs >= 3) {
            reg.type = REG_CIRCLE;
            parse_center(f, args, is_sky, &reg.cx, &reg.cy);
            reg.r1 = parse_ds9_angle_pix(f, args[2], is_sky);
            add_region(f, reg);
        } else if (strcmp(shape, "ellipse") == 0 && nargs >= 4) {
            reg.type = REG_ELLIPSE;
            parse_center(f, args, is_sky, &reg.cx, &reg.cy);
            reg.r1 = parse_ds9_angle_pix(f, args[2], is_sky);
            reg.r2 = parse_ds9_angle_pix(f, args[3], is_sky);
            reg.angle_deg = nargs >= 5 ? g_ascii_strtod(args[4], NULL) : 0.0;
            add_region(f, reg);
        } else if (strcmp(shape, "box") == 0 && nargs >= 4) {
            reg.type = REG_RECT;
            parse_center(f, args, is_sky, &reg.cx, &reg.cy);
            reg.r1 = 0.5 * parse_ds9_angle_pix(f, args[2], is_sky);
            reg.r2 = 0.5 * parse_ds9_angle_pix(f, args[3], is_sky);
            reg.angle_deg = nargs >= 5 ? g_ascii_strtod(args[4], NULL) : 0.0;
            add_region(f, reg);
        } else if (strcmp(shape, "annulus") == 0 && nargs >= 4) {
            /* annulus(x,y,r1,r2,...,rn) or annulus(x,y,inner,outer,n=N) */
            reg.type = REG_ANNULUS;
            parse_center(f, args, is_sky, &reg.cx, &reg.cy);
            int nn = 0;
            for (int i = 2; i < nargs; i++)
                if (!strncmp(args[i], "n=", 2)) nn = atoi(args[i] + 2);
            if (nn > 0 && nargs >= 5) {
                annulus_set_equal(&reg, parse_ds9_angle_pix(f, args[2], is_sky), parse_ds9_angle_pix(f, args[3], is_sky), nn);
            } else {
                for (int i = 2; i < nargs && reg.ann_n < MAX_ANN_RADII; i++)
                    if (strncmp(args[i], "n=", 2)) reg.ann_r[reg.ann_n++] = parse_ds9_angle_pix(f, args[i], is_sky);
                qsort(reg.ann_r, (size_t)reg.ann_n, sizeof(double), cmp_double);
                if (reg.ann_n < 2) continue;
                reg.r1 = reg.ann_r[0];
                reg.r2 = reg.ann_r[reg.ann_n - 1];
            }
            add_region(f, reg);
        } else if (strcmp(shape, "line") == 0 && nargs >= 4) {
            double ax, ay, bx, by;
            parse_center(f, args, is_sky, &ax, &ay);
            parse_center(f, args + 2, is_sky, &bx, &by);
            reg.type = REG_LINE;
            line_set_ends(&reg, ax, ay, bx, by);
            if (reg.r1 > 0) add_region(f, reg);
        } else if (strcmp(shape, "polygon") == 0 && nargs >= 6 && (nargs % 2 == 0)) {
            reg.type = REG_POLYGON;
            reg.poly_n = nargs / 2;
            reg.poly_x = malloc((size_t)reg.poly_n * sizeof(double));
            reg.poly_y = malloc((size_t)reg.poly_n * sizeof(double));
            if (!reg.poly_x || !reg.poly_y) { free(reg.poly_x); free(reg.poly_y); continue; }
            for (int i = 0; i < reg.poly_n; i++)
                parse_center(f, &args[2 * i], is_sky, &reg.poly_x[i], &reg.poly_y[i]);
            add_region(f, reg);
        }
    }
    fclose(fp);
    f->batch_regions = false;
    recalc_fluxes(f);
    gtk_widget_queue_draw(f->area);
}

void save_ds9_file(const Frame *f, const char *filepath) {
    FILE *fp = fopen(filepath, "w");
    if (!fp) return;

    fprintf(fp, "# Region file format: DS9 version 4.1\n");
    fprintf(fp, "global width=2 font=\"helvetica 10 normal roman\"\n");
    bool use_sky = f->img.has_wcs && !f->img.is_galactic;
    fprintf(fp, "%s\n", use_sky ? "fk5" : "image");

    double pix_scale_arcsec = pixel_scale_arcsec(&f->img);

    for (int i = 0; i < f->num_regions; i++) {
        const DS9Region *reg = &f->regions[i];
        char tag[200];
        {
            char props[160];
            double rr, rg, rb;
            region_rgb(reg, false, &rr, &rg, &rb);
            if (reg->style.has_color || reg->style.width > 0 || reg->style.dash != LS_SOLID) {
                ds9_style_props(&reg->style, rr, rg, rb, region_width(reg), props, sizeof(props));
                if (!reg->style.has_color)    /* keep the role colour by name */
                    memcpy(props, reg->role == ROLE_BACKGROUND ? "color=red    " : "color=green  ", 13);
            } else snprintf(props, sizeof(props), "color=%s", reg->role == ROLE_BACKGROUND ? "red" : "green");
            snprintf(tag, sizeof(tag), " # %s%s", props, reg->role == ROLE_BACKGROUND ? " background" : "");
        }

        if (use_sky) {
            double ra = 0, dec = 0;
            pix_to_world(&f->img, reg->cx, reg->cy, &ra, &dec);
            if (reg->type == REG_CIRCLE) {
                fprintf(fp, "circle(%.7f,%.7f,%.4f\")%s\n", ra, dec, reg->r1 * pix_scale_arcsec, tag);
            } else if (reg->type == REG_ELLIPSE) {
                fprintf(fp, "ellipse(%.7f,%.7f,%.4f\",%.4f\",%.2f)%s\n", ra, dec,
                        reg->r1 * pix_scale_arcsec, reg->r2 * pix_scale_arcsec, reg->angle_deg, tag);
            } else if (reg->type == REG_RECT) {
                fprintf(fp, "box(%.7f,%.7f,%.4f\",%.4f\",%.2f)%s\n", ra, dec,
                        2.0 * reg->r1 * pix_scale_arcsec, 2.0 * reg->r2 * pix_scale_arcsec,
                        reg->angle_deg, tag);
            } else if (reg->type == REG_ANNULUS && reg->ann_n >= 2) {
                fprintf(fp, "annulus(%.7f,%.7f", ra, dec);
                for (int k = 0; k < reg->ann_n; k++) fprintf(fp, ",%.4f\"", reg->ann_r[k] * pix_scale_arcsec);
                fprintf(fp, ")%s\n", tag);
            } else if (reg->type == REG_LINE) {
                double ax, ay, bx, by, ra1 = 0, de1 = 0, ra2 = 0, de2 = 0;
                line_ends(reg, &ax, &ay, &bx, &by);
                pix_to_world(&f->img, ax, ay, &ra1, &de1);
                pix_to_world(&f->img, bx, by, &ra2, &de2);
                fprintf(fp, "line(%.7f,%.7f,%.7f,%.7f) # line=0 1 %s\n", ra1, de1, ra2, de2, tag + 3);
            } else if (reg->type == REG_POLYGON && reg->poly_n >= 3) {
                fprintf(fp, "polygon(");
                for (int v = 0; v < reg->poly_n; v++) {
                    double vra = 0, vdec = 0;
                    pix_to_world(&f->img, reg->poly_x[v], reg->poly_y[v], &vra, &vdec);
                    fprintf(fp, "%s%.7f,%.7f", v > 0 ? "," : "", vra, vdec);
                }
                fprintf(fp, ")%s\n", tag);
            }
        } else {
            if (reg->type == REG_CIRCLE) {
                fprintf(fp, "circle(%.2f,%.2f,%.2f)%s\n", reg->cx + 1.0, reg->cy + 1.0, reg->r1, tag);
            } else if (reg->type == REG_ELLIPSE) {
                fprintf(fp, "ellipse(%.2f,%.2f,%.2f,%.2f,%.2f)%s\n",
                        reg->cx + 1.0, reg->cy + 1.0, reg->r1, reg->r2, reg->angle_deg, tag);
            } else if (reg->type == REG_RECT) {
                fprintf(fp, "box(%.2f,%.2f,%.2f,%.2f,%.2f)%s\n", reg->cx + 1.0, reg->cy + 1.0,
                        2.0 * reg->r1, 2.0 * reg->r2, reg->angle_deg, tag);
            } else if (reg->type == REG_ANNULUS && reg->ann_n >= 2) {
                fprintf(fp, "annulus(%.2f,%.2f", reg->cx + 1.0, reg->cy + 1.0);
                for (int k = 0; k < reg->ann_n; k++) fprintf(fp, ",%.3f", reg->ann_r[k]);
                fprintf(fp, ")%s\n", tag);
            } else if (reg->type == REG_LINE) {
                double ax, ay, bx, by;
                line_ends(reg, &ax, &ay, &bx, &by);
                fprintf(fp, "line(%.2f,%.2f,%.2f,%.2f) # line=0 1 %s\n", ax + 1.0, ay + 1.0, bx + 1.0, by + 1.0, tag + 3);
            } else if (reg->type == REG_POLYGON && reg->poly_n >= 3) {
                fprintf(fp, "polygon(");
                for (int v = 0; v < reg->poly_n; v++)
                    fprintf(fp, "%s%.2f,%.2f", v > 0 ? "," : "", reg->poly_x[v] + 1.0, reg->poly_y[v] + 1.0);
                fprintf(fp, ")%s\n", tag);
            }
        }
    }
    fclose(fp);
}

