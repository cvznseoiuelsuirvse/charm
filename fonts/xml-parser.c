#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util/log.h"
#include "util/helpers.h"
#include "fonts/xml-parser.h"

#define XML_ATTR_PAIRS 8

int xml_parser_parse(struct xml_parser *parser, char *buffer, size_t buffer_len) {
  int inside_tag              = 0;
  int inside_brackets         = 0;
  int reading_tag_name        = 0;
  int reading_content         = 0;
  int reading_tag_attr_key    = 0;
  int reading_tag_attr_value  = 0;

  int pin = 0;
  int pin2 = 0;
  int cur = 0;
  char c;

  size_t attrs_n = 0;
  char *attrs[XML_ATTR_PAIRS * 2] = {NULL};

  do {
    c = buffer[cur];

    if (c == '<') {
      if (buffer_len > cur + 2) {
        char *c_next = buffer + cur + 1;
        if (*c_next == '!' && *(c_next+1) == '-' && *(c_next+2) == '-') {
          while (!((c = buffer[cur++]) == '-' && (c = buffer[cur++]) == '-' &&
                 (c = buffer[cur++]) == '>'))
            ;
          continue;
        } else if (*c_next == '?' || *c_next == '!') {
          while ((c = buffer[cur++]) != '>');
          continue;
        }
      }

      if (inside_brackets) {
        chrm_log(CHRM_LOG_ERROR, "illegal tag opening. cursor already inside brackets\n"
                           "AT: %.*s\n", 20, buffer + cur);
        return -1;
      }

      if (reading_content) {
        if (parser->tag_content) {
          buffer[cur] = '\0';
          parser->tag_content(buffer + pin, cur - pin, parser->userdata);
          buffer[cur] = c;
        }
        reading_content = 0;
      }

      reading_tag_name = 1;
      inside_brackets = 1;
      pin = cur+1;

      inside_tag = buffer[pin] == '/' ? 0 : 1;

    } else if (c == '>') {
      if (!inside_brackets) {
        chrm_log(CHRM_LOG_ERROR, "illegal tag closing. cursor outside of brackets\n"
                           "AT: %.*s\n", 200, buffer + cur - 100);
        return -1;
      }

      attrs[attrs_n] = NULL;
      attrs_n = 0;
      inside_brackets = 0;
      reading_tag_name = 0;

      buffer[cur] = '\0';
      if (!inside_tag && parser->tag_end)
        parser->tag_end(buffer + pin + 1, parser->userdata);
      else if (parser->tag_start)
        parser->tag_start(buffer + pin, (const char **)attrs, parser->userdata);

      buffer[cur] = c;

    } else if (c == ' ' && inside_brackets) {
      reading_tag_name = 0;
      buffer[cur] = '\0';
    } else if (inside_brackets && !reading_tag_name) {
      if (!reading_tag_attr_key && !reading_tag_attr_value) {
        reading_tag_attr_key = 1;
        pin2 = cur;

      } else if (reading_tag_attr_key && c == '=') {
        reading_tag_attr_key = 0;
        reading_tag_attr_value = 1;

        if (attrs_n >= LENGTH(attrs)) {
          chrm_log(CHRM_LOG_ERROR, "too many attrs");
          return -1;
        }

        buffer[cur] = '\0';
        attrs[attrs_n++] = buffer + pin2;

        cur += 2;
        pin2 = cur;

      } else if (reading_tag_attr_value && c == '"') {
        reading_tag_attr_value = 0;
        buffer[cur] = '\0';
        attrs[attrs_n++] = buffer + pin2;
      }

    } else if (!inside_brackets && inside_tag && !reading_content) {
      pin = cur;
      reading_content = 1;
    }

    cur++;
  } while (cur < buffer_len || c != 0);

  return 0;
}

void xml_parser_set_handlers(struct xml_parser *parser, void *userdata,
                             xml_tag_start_handler start,
                             xml_tag_end_handler end,
                             xml_tag_content_handler content) {
  parser->userdata = userdata;
  parser->tag_start = start;
  parser->tag_end = end;
  parser->tag_content = content;
}
