// ginput : souris et clavier « fantômes » pour une application donnée.
// Les événements sont postés directement au processus (CGEventPostToPid) avec le numéro de fenêtre
// sous le point : le curseur système ne bouge pas, l'application n'a pas besoin d'être devant.
// La position virtuelle est écrite dans un fichier pour le halo (ghostcursor).
//   ginput APP move x y | click x y [cmd|shift|ctrl|alt]... | dblclick x y | rclick x y
//              drag x1 y1 x2 y2 [pas] [ms] | wheel x y delta | key <nom|code> [mods]... | type "texte"
//              win [filtre] | shot NOM.png [filtre]   (capture la fenêtre même cachée derrière d'autres)
#include <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static pid_t gPid = 0;
static const char* gPosFile = NULL;

static void savePos(CGPoint p){ if(!gPosFile)return; FILE* f=fopen(gPosFile,"w"); if(f){fprintf(f,"%.0f %.0f\n",p.x,p.y);fclose(f);} }

static int ownerPidOf(CFDictionaryRef w){ int pid=0; CFNumberRef n=CFDictionaryGetValue(w,kCGWindowOwnerPID); if(n)CFNumberGetValue(n,kCFNumberIntType,&pid); return pid; }
static int numberOf(CFDictionaryRef w){ int id=0; CFNumberRef n=CFDictionaryGetValue(w,kCGWindowNumber); if(n)CFNumberGetValue(n,kCFNumberIntType,&id); return id; }
static CGRect boundsOf(CFDictionaryRef w){ CGRect r=CGRectZero; CGRectMakeWithDictionaryRepresentation(CFDictionaryGetValue(w,kCGWindowBounds),&r); return r; }
static void nameOf(CFDictionaryRef w, char* out, size_t n){ out[0]=0; CFStringRef s=CFDictionaryGetValue(w,kCGWindowName); if(s)CFStringGetCString(s,out,n,kCFStringEncodingUTF8); }

/** Fenêtre de l'application la plus en avant contenant le point (0 si aucune). */
static int windowAt(CGPoint p){
    CFArrayRef wins=CGWindowListCopyWindowInfo(kCGWindowListOptionAll|kCGWindowListExcludeDesktopElements,kCGNullWindowID);
    int found=0;
    for(CFIndex i=0;i<CFArrayGetCount(wins)&&!found;++i){ CFDictionaryRef w=CFArrayGetValueAtIndex(wins,i);
        if(ownerPidOf(w)!=gPid)continue; int layer=0; CFNumberRef ln=CFDictionaryGetValue(w,kCGWindowLayer); if(ln)CFNumberGetValue(ln,kCFNumberIntType,&layer); if(layer!=0)continue; if(CGRectContainsPoint(boundsOf(w),p))found=numberOf(w); }
    CFRelease(wins); return found;
}

static pid_t findPid(const char* app){
    CFArrayRef wins=CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID); pid_t pid=0;
    for(CFIndex i=0;i<CFArrayGetCount(wins)&&!pid;++i){ CFDictionaryRef w=CFArrayGetValueAtIndex(wins,i);
        char owner[256]=""; CFStringRef o=CFDictionaryGetValue(w,kCGWindowOwnerName); if(o)CFStringGetCString(o,owner,sizeof owner,kCFStringEncodingUTF8);
        if(!strcmp(owner,app))pid=ownerPidOf(w); }
    CFRelease(wins); return pid;
}

static CGEventFlags modsFrom(int argc,char**argv,int from){ CGEventFlags f=0; for(int i=from;i<argc;++i){ if(!strcmp(argv[i],"cmd"))f|=kCGEventFlagMaskCommand; else if(!strcmp(argv[i],"shift"))f|=kCGEventFlagMaskShift; else if(!strcmp(argv[i],"ctrl"))f|=kCGEventFlagMaskControl; else if(!strcmp(argv[i],"alt"))f|=kCGEventFlagMaskAlternate; } return f; }

static void post(CGEventRef e, CGPoint p, int withWindow){
    if(withWindow){ int win=windowAt(p); if(win){ CGEventSetIntegerValueField(e,kCGMouseEventWindowUnderMousePointer,win); CGEventSetIntegerValueField(e,kCGMouseEventWindowUnderMousePointerThatCanHandleThisEvent,win);} }
    CGEventPostToPid(gPid,e); CFRelease(e);
}
static void mouse(CGEventType t, CGPoint p, CGMouseButton b, CGEventFlags f, int clicks){
    CGEventRef e=CGEventCreateMouseEvent(NULL,t,p,b); CGEventSetFlags(e,f); if(clicks)CGEventSetIntegerValueField(e,kCGMouseEventClickState,clicks);
    post(e,p,1); savePos(p);
}
static int keycode(const char* s){
    struct {const char* n; int c;} tbl[]={{"esc",53},{"return",36},{"enter",36},{"space",49},{"tab",48},{"up",126},{"down",125},{"left",123},{"right",124},{"delete",51},
        {"a",0},{"s",1},{"d",2},{"f",3},{"h",4},{"g",5},{"z",6},{"x",7},{"c",8},{"v",9},{"b",11},{"q",12},{"w",13},{"e",14},{"r",15},{"y",16},{"t",17},
        {"1",18},{"2",19},{"3",20},{"4",21},{"6",22},{"5",23},{"9",25},{"7",26},{"8",28},{"0",29},{"o",31},{"u",32},{"i",34},{"p",35},{"l",37},{"j",38},{"k",40},{"n",45},{"m",46}};
    for(size_t i=0;i<sizeof tbl/sizeof *tbl;++i) if(!strcmp(tbl[i].n,s)) return tbl[i].c; return atoi(s); }
static void key(int kc, CGEventFlags f, const UniChar* ch){
    CGEventRef d=CGEventCreateKeyboardEvent(NULL,(CGKeyCode)kc,true); CGEventSetFlags(d,f); if(ch)CGEventKeyboardSetUnicodeString(d,1,ch); CGEventPostToPid(gPid,d); CFRelease(d); usleep(15000);
    CGEventRef u=CGEventCreateKeyboardEvent(NULL,(CGKeyCode)kc,false); CGEventSetFlags(u,f); if(ch)CGEventKeyboardSetUnicodeString(u,1,ch); CGEventPostToPid(gPid,u); CFRelease(u); usleep(10000);
}

int main(int argc,char**argv){
    if(argc<3){fprintf(stderr,"usage: ginput APP commande …\n");return 2;}
    gPid=findPid(argv[1]); if(!gPid){fprintf(stderr,"application introuvable : %s\n",argv[1]);return 1;}
    gPosFile=getenv("GHOST_POS");
    const char* cmd=argv[2]; char** a=argv+2; int n=argc-2; // a[0]=commande
    if(!strcmp(cmd,"displays")){ CGDirectDisplayID ids[16]; uint32_t n=0; CGGetActiveDisplayList(16,ids,&n);
        for(uint32_t i=0;i<n;++i){ CGRect b=CGDisplayBounds(ids[i]); printf("%u\t%.0f %.0f %.0f %.0f%s\n",ids[i],b.origin.x,b.origin.y,b.size.width,b.size.height,CGDisplayIsMain(ids[i])?"\tprincipal":""); } return 0; }
    if(!strcmp(cmd,"win")||!strcmp(cmd,"winall")||!strcmp(cmd,"shot")){
        CFArrayRef wins=CGWindowListCopyWindowInfo((!strcmp(cmd,"win")?kCGWindowListOptionOnScreenOnly:kCGWindowListOptionAll)|kCGWindowListExcludeDesktopElements,kCGNullWindowID);
        const char* filter=!strcmp(cmd,"shot")?(n>2?a[2]:NULL):(n>1?a[1]:NULL); int done=0;
        for(CFIndex i=0;i<CFArrayGetCount(wins);++i){ CFDictionaryRef w=CFArrayGetValueAtIndex(wins,i); if(ownerPidOf(w)!=gPid)continue;
            char name[256]; nameOf(w,name,sizeof name); CGRect r=boundsOf(w); int id=numberOf(w);
            if(filter&&!strstr(name,filter))continue;
            if(strcmp(cmd,"shot")){ int onscreen=CFDictionaryGetValue(w,kCGWindowIsOnscreen)==kCFBooleanTrue; printf("%d\t%s\t%.0f %.0f %.0f %.0f\t%s\n",id,name,r.origin.x,r.origin.y,r.size.width,r.size.height,onscreen?"visible":"hors écran"); }
            else if(!done){ char c[600]; snprintf(c,sizeof c,"screencapture -x -o -l %d \"%s\"",id,a[1]); done=system(c)==0; printf("%s (%s %.0f,%.0f %.0fx%.0f)\n",a[1],name,r.origin.x,r.origin.y,r.size.width,r.size.height); }
        }
        CFRelease(wins); return 0; }
    if(!strcmp(cmd,"type")){ CFStringRef s=CFStringCreateWithCString(NULL,a[1],kCFStringEncodingUTF8); CFIndex len=CFStringGetLength(s);
        for(CFIndex i=0;i<len;++i){ UniChar ch=CFStringGetCharacterAtIndex(s,i); key(0,0,&ch);} CFRelease(s); return 0; }
    if(!strcmp(cmd,"key")){ key(keycode(a[1]),modsFrom(n,a,2),NULL); return 0; }
    CGPoint p=CGPointMake(atof(a[1]),atof(a[2]));
    if(!strcmp(cmd,"move")){ mouse(kCGEventMouseMoved,p,kCGMouseButtonLeft,0,0); return 0; }
    if(!strcmp(cmd,"wheel")){ int delta=atoi(a[3]); mouse(kCGEventMouseMoved,p,kCGMouseButtonLeft,0,0); usleep(20000);
        CGEventRef e=CGEventCreateScrollWheelEvent(NULL,kCGScrollEventUnitLine,1,delta); CGEventSetLocation(e,p); post(e,p,1); return 0; }
    if(!strcmp(cmd,"click")||!strcmp(cmd,"dblclick")){ CGEventFlags f=modsFrom(n,a,3); int count=!strcmp(cmd,"dblclick")?2:1;
        mouse(kCGEventMouseMoved,p,kCGMouseButtonLeft,f,0); usleep(30000);
        for(int c=1;c<=count;++c){ mouse(kCGEventLeftMouseDown,p,kCGMouseButtonLeft,f,c); usleep(30000); mouse(kCGEventLeftMouseUp,p,kCGMouseButtonLeft,f,c); usleep(50000);} return 0; }
    if(!strcmp(cmd,"rclick")){ mouse(kCGEventMouseMoved,p,kCGMouseButtonLeft,0,0); usleep(30000); mouse(kCGEventRightMouseDown,p,kCGMouseButtonRight,0,1); usleep(40000); mouse(kCGEventRightMouseUp,p,kCGMouseButtonRight,0,1); return 0; }
    if(!strcmp(cmd,"drag")){ CGPoint b=CGPointMake(atof(a[3]),atof(a[4])); int steps=n>5?atoi(a[5]):20; int ms=n>6?atoi(a[6]):15;
        mouse(kCGEventMouseMoved,p,kCGMouseButtonLeft,0,0); usleep(40000); mouse(kCGEventLeftMouseDown,p,kCGMouseButtonLeft,0,1); usleep(ms*1000);
        for(int i=1;i<=steps;++i){ CGPoint q=CGPointMake(p.x+(b.x-p.x)*i/steps,p.y+(b.y-p.y)*i/steps); mouse(kCGEventLeftMouseDragged,q,kCGMouseButtonLeft,0,1); usleep(ms*1000);}
        mouse(kCGEventLeftMouseUp,b,kCGMouseButtonLeft,0,1); return 0; }
    fprintf(stderr,"commande inconnue\n"); return 2;
}
