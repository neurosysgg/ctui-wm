/* Filter lists (filter.h): the stand-ins a $redirect= / $redirect-rule=
 * names -- by uBlock Origin's names and their aliases -- served instead
 * of what was blocked: nothing (a script, a text, JSON, a frame), a
 * transparent picture, and scripts standing in for the trackers' a page
 * calls into (Google Analytics, Tag Manager, AdSense, Publisher Tag,
 * comScore), so a page's own code finds what it calls and goes on. */
#define _POSIX_C_SOURCE 200809L

#include "web/filter.h"

#include <string.h>

/* a transparent GIF, 1 x 1 */
static const char GIF[] = "GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff"
                          "\xff\xff!\xf9\x04\x01\x00\x00\x00\x00,\x00\x00\x00"
                          "\x00\x01\x00\x01\x00\x00\x02\x02"
                          "D\x01\x00;";

static const char NOOP_JS[] = "(function(){})();";

/* ga(): calls back what asks to be called back; dataLayer's
 * eventCallback too */
static const char GA_JS[] =
    "(function(){var w=window,noop=function(){},name=w.GoogleAnalyticsObject"
    "||'ga',old=w[name];var ga=function(){var a=arguments,o=a[a.length-1];"
    "if(o&&typeof o==='object'&&typeof o.hitCallback==='function'){try{"
    "o.hitCallback();}catch(e){}}};var t={get:function(){return '';},set:"
    "noop,send:noop};ga.create=function(){return t;};ga.getByName=function()"
    "{return t;};ga.getAll=function(){return [t];};ga.remove=noop;ga.loaded="
    "true;w[name]=ga;if(old&&Array.isArray(old.q)){old.q.forEach(function(a)"
    "{ga.apply(null,a);});}var dl=w.dataLayer;if(dl&&typeof dl.push==="
    "'function'){var cb=function(it){if(it&&typeof it.eventCallback==="
    "'function'){setTimeout(it.eventCallback,1);}};if(Array.isArray(dl)){"
    "dl.forEach(cb);}var push=dl.push;dl.push=function(it){cb(it);return "
    "push.apply(dl,arguments);};}})();";

/* ga.js's _gaq / _gat */
static const char GAQ_JS[] =
    "(function(){var w=window,noop=function(){},old=w._gaq;var t={"
    "_trackPageview:noop,_trackEvent:noop,_setAccount:noop,_set:noop,"
    "_setDomainName:noop};var q={push:function(a){if(typeof a==='function')"
    "{try{a();}catch(e){}}return 1;}};w._gaq=q;w._gat={_getTracker:"
    "function(){return t;},_createTracker:function(){return t;}};if("
    "Array.isArray(old)){old.forEach(function(a){q.push(a);});}})();";

/* gtm.js: dataLayer's callbacks called, its anti-flicker hiding ended */
static const char GTM_JS[] =
    "(function(){var dl=window.dataLayer;if(!dl||typeof dl!=='object')"
    "return;if(dl.hide&&typeof dl.hide.end==='function'){try{dl.hide.end();"
    "}catch(e){}}if(typeof dl.push!=='function')return;var cb=function(it){"
    "if(it&&typeof it.eventCallback==='function'){setTimeout("
    "it.eventCallback,1);}};if(Array.isArray(dl)){dl.forEach(cb);}var push="
    "dl.push;dl.push=function(it){cb(it);return push.apply(dl,arguments);};"
    "})();";

static const char ADSBYGOOGLE_JS[] =
    "(function(){window.adsbygoogle={loaded:true,push:function(){}};})();";

/* googletag: slots that take every call, its command queue run */
static const char GPT_JS[] =
    "(function(){var noop=function(){},self=function(){return this;};var "
    "slot={addService:self,setTargeting:self,defineSizeMapping:self,"
    "setCollapseEmptyDiv:self,clearTargeting:self,setClickUrl:self,"
    "getSlotElementId:function(){return '';}};var pubads={addEventListener:"
    "self,enableSingleRequest:self,disableInitialLoad:self,collapseEmptyDivs:"
    "self,setTargeting:self,enableLazyLoad:self,setPrivacySettings:self,"
    "refresh:noop,clear:noop,getSlots:function(){return [];}};var gt="
    "window.googletag||{},q=Array.isArray(gt.cmd)?gt.cmd:[];gt.apiReady="
    "true;gt.pubadsReady=true;gt.defineSlot=function(){return slot;};"
    "gt.defineOutOfPageSlot=gt.defineSlot;gt.pubads=function(){return "
    "pubads;};gt.enableServices=noop;gt.display=noop;gt.destroySlots=noop;"
    "gt.sizeMapping=function(){var b={addSize:function(){return b;},build:"
    "function(){return [];}};return b;};gt.cmd={push:function(f){try{f();}"
    "catch(e){}return 1;}};window.googletag=gt;q.forEach(function(f){"
    "gt.cmd.push(f);});})();";

static const char COMSCORE_JS[] =
    "(function(){window.COMSCORE={beacon:function(){},purge:function(){"
    "window._comscore=[];}};})();";

static const struct {
  const char *names; /* NUL after each, an empty one at the end */
  const char *body;
  size_t len;
  const char *type;
} RES[] = {
    {"noop.js\0noopjs\0", NOOP_JS, sizeof NOOP_JS - 1, "text/javascript"},
    {"noop.txt\0nooptext\0empty\0", "", 0, "text/plain"},
    {"noop.json\0noopjson\0", "{}", 2, "application/json"},
    {"noop.html\0noopframe\0", "<!DOCTYPE html>", 15, "text/html"},
    {"1x1.gif\0"
     "1x1-transparent.gif\0"
     "2x2.png\0"
     "2x2-transparent.png\0"
     "3x2.png\0"
     "3x2-transparent.png\0"
     "32x32.png\0"
     "32x32-transparent.png\0",
     GIF, sizeof GIF - 1, "image/gif"},
    {"noopmp3-0.1s\0noop-0.1s.mp3\0noopmp4-1s\0noop-1s.mp4\0", "", 0,
     "audio/mpeg"},
    {"google-analytics_analytics.js\0google-analytics.com/analytics.js\0",
     GA_JS, sizeof GA_JS - 1, "text/javascript"},
    {"google-analytics_ga.js\0google-analytics.com/ga.js\0", GAQ_JS,
     sizeof GAQ_JS - 1, "text/javascript"},
    {"googletagmanager_gtm.js\0googletagmanager.com/gtm.js\0", GTM_JS,
     sizeof GTM_JS - 1, "text/javascript"},
    {"googlesyndication_adsbygoogle.js\0"
     "googlesyndication.com/adsbygoogle.js\0",
     ADSBYGOOGLE_JS, sizeof ADSBYGOOGLE_JS - 1, "text/javascript"},
    {"googletagservices_gpt.js\0googletagservices.com/gpt.js\0", GPT_JS,
     sizeof GPT_JS - 1, "text/javascript"},
    {"scorecardresearch_beacon.js\0scorecardresearch.com/beacon.js\0",
     COMSCORE_JS, sizeof COMSCORE_JS - 1, "text/javascript"},
};

int ctui_wm_filter_resource(const char *name, const char **body, size_t *len,
                            const char **type) {
  if (!name) {
    return -1;
  }

  size_t text_len = strcspn(name, ":"); /* its priority after a colon */
  for (size_t i = 0; i < sizeof RES / sizeof *RES; i++) {
    for (const char *alias_at = RES[i].names; *alias_at;
         alias_at += strlen(alias_at) + 1) {
      if (strlen(alias_at) == text_len && !strncmp(alias_at, name, text_len)) {
        *body = RES[i].body;
        *len = RES[i].len;
        *type = RES[i].type;

        return 0;
      }
    }
  }

  return -1;
}
