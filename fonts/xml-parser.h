#ifndef CHARM_FONTCFG_XML_PARSER_H
#define CHARM_FONTCFG_XML_PARSER_H

#include <stdio.h>

typedef void (*xml_tag_start_handler)(const char *name, const char **attrs, void *userdata);
typedef void (*xml_tag_content_handler)(const char *content, size_t len, void *userdata);
typedef void (*xml_tag_end_handler)(const char *name, void *userdata);

struct xml_parser {
  xml_tag_start_handler tag_start;
  xml_tag_content_handler tag_content;
  xml_tag_end_handler tag_end;
  void *userdata;
};
int xml_parser_parse(struct xml_parser *parser, char *buffer, size_t buffer_len);
void xml_parser_set_handlers(struct xml_parser *parser, void *userdata,
                             xml_tag_start_handler start,
                             xml_tag_end_handler end,
                             xml_tag_content_handler content);
#endif
