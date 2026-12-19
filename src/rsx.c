/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_rsx.h"
#include "text.h"
struct cpm_rsx_link {
  struct cpm_rsx_link *next;
  cpm_context *context;
  char *name;
  cpm_rsx_handler handler;
  void *opaque;
  void (*destroy)(void *);
};
int cpm_bdos_base(cpm_bdos_call *, unsigned, unsigned *);
static int dispatch(cpm_rsx_link *link, cpm_bdos_call *b, unsigned function,
                    unsigned *result) {
  return link ? link->handler(link, link->opaque, b, function, result)
              : cpm_bdos_base(b, function, result);
}
int cpm_rsx_install(cpm_context *c, const char *name, cpm_rsx_handler handler,
                    void *opaque, void (*destroy)(void *)) {
  cpm_rsx_link *p;
  cpm_text text = {0};
  int r;
  if (!c || !name || !*name || !handler)
    return CPM_INVALID;
  if (c->rsx_active)
    return CPM_BUSY;
  for (p = c->rsx; p; p = p->next)
    if (cpm_equal(p->name, name))
      return CPM_EXISTS;
  r = cpm_text_string(c, &text, name);
  if (r)
    return r;
  p = c->platform.allocate(c->platform.opaque, sizeof(*p));
  if (!p) {
    cpm_text_free(c, &text);
    return CPM_NOMEM;
  }
  p->name = text.data;
  p->context = c;
  p->handler = handler;
  p->opaque = opaque;
  p->destroy = destroy;
  p->next = c->rsx;
  c->rsx = p;
  return CPM_OK;
}
int cpm_rsx_remove(cpm_context *c, const char *name) {
  cpm_rsx_link **slot, *p;
  if (!c || !name)
    return CPM_INVALID;
  if (c->rsx_active)
    return CPM_BUSY;
  slot = (cpm_rsx_link **)&c->rsx;
  while ((p = *slot) != NULL) {
    if (cpm_equal(p->name, name)) {
      *slot = p->next;
      if (p->destroy)
        p->destroy(p->opaque);
      cpm_free(c, p->name);
      cpm_free(c, p);
      return CPM_OK;
    }
    slot = &p->next;
  }
  return CPM_NOT_FOUND;
}
int cpm_rsx_next(cpm_rsx_link *link, cpm_bdos_call *b, unsigned function,
                 unsigned *result) {
  if (!link || !b || b->context != link->context || !result ||
      !b->context->rsx_active)
    return CPM_INVALID;
  return dispatch(link->next, b, function, result);
}
int cpm_rsx_invoke(cpm_context *c, const cpm_rsx_request *request,
                   unsigned *result) {
  cpm_rsx_link *p;
  cpm_bdos_call call = {0};
  int r;
  if (!c || !request || !request->name || !result ||
      (request->size && !request->data))
    return CPM_INVALID;
  for (p = c->rsx; p; p = p->next)
    if (cpm_equal(p->name, request->name)) {
      call.context = c;
      call.dma = request->data;
      call.dma_size = request->size;
      if (c->rsx_active == UINT_MAX)
        return CPM_RANGE;
      ++c->rsx_active;
      r = p->handler(p, p->opaque, &call, request->function, result);
      --c->rsx_active;
      return r;
    }
  return CPM_NOT_FOUND;
}
void cpm_rsx_destroy(cpm_context *c) {
  cpm_rsx_link *p, *next;
  for (p = c->rsx; p; p = next) {
    next = p->next;
    if (p->destroy)
      p->destroy(p->opaque);
    cpm_free(c, p->name);
    cpm_free(c, p);
  }
  c->rsx = NULL;
}
int cpm_bdos(cpm_bdos_call *b, unsigned function, unsigned *result) {
  int r;
  if (!b || !b->context || !result)
    return CPM_INVALID;
  *result = 0;
  if (b->context->rsx_active == UINT_MAX)
    return CPM_RANGE;
  ++b->context->rsx_active;
  r = dispatch(b->context->rsx, b, function, result);
  --b->context->rsx_active;
  return r;
}
