// gax : pilotage d'une application par l'API d'accessibilité, sans souris ni clavier, quel que soit le bureau.
//   gax APP tree [profondeur]            arbre des éléments (rôle, titre, valeur, position, taille)
//   gax APP find "texte"                 éléments dont le titre, la description ou la valeur contient le texte
//   gax APP press "texte" [n]            AXPress sur le n-ième élément (1 par défaut) qui correspond
//   gax APP set "texte" valeur [n]       AXValue (nombre ou texte) sur l'élément
//   gax APP action "texte" AXNom [n]     une action nommée (AXShowMenu, AXIncrement, …)
//   gax APP actions "texte"              actions disponibles de l'élément
//   gax APP at x y                       élément sous un point (coordonnées écran)
#include <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pid_t findPid(const char* app){
    CFArrayRef wins=CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID); pid_t pid=0;
    for(CFIndex i=0;i<CFArrayGetCount(wins)&&!pid;++i){ CFDictionaryRef w=CFArrayGetValueAtIndex(wins,i);
        char owner[256]=""; CFStringRef o=CFDictionaryGetValue(w,kCGWindowOwnerName); if(o)CFStringGetCString(o,owner,sizeof owner,kCFStringEncodingUTF8);
        if(!strcmp(owner,app)){ CFNumberRef n=CFDictionaryGetValue(w,kCGWindowOwnerPID); if(n)CFNumberGetValue(n,kCFNumberIntType,&pid);} }
    CFRelease(wins); return pid;
}
static void str(AXUIElementRef e, CFStringRef attr, char* out, size_t n){
    out[0]=0; CFTypeRef v=NULL; if(AXUIElementCopyAttributeValue(e,attr,&v)!=kAXErrorSuccess||!v)return;
    if(CFGetTypeID(v)==CFStringGetTypeID())CFStringGetCString(v,out,n,kCFStringEncodingUTF8);
    else if(CFGetTypeID(v)==CFNumberGetTypeID()){double d=0;CFNumberGetValue(v,kCFNumberDoubleType,&d);snprintf(out,n,"%g",d);}
    else if(CFGetTypeID(v)==CFBooleanGetTypeID())snprintf(out,n,"%s",CFBooleanGetValue(v)?"true":"false");
    else if(CFGetTypeID(v)==CFAttributedStringGetTypeID())CFStringGetCString(CFAttributedStringGetString(v),out,n,kCFStringEncodingUTF8);
    CFRelease(v);
}
static int frame(AXUIElementRef e, CGPoint* p, CGSize* s){
    CFTypeRef v=NULL; int ok=0;
    if(AXUIElementCopyAttributeValue(e,kAXPositionAttribute,&v)==kAXErrorSuccess&&v){ok=AXValueGetValue(v,kAXValueTypeCGPoint,p);CFRelease(v);}
    if(ok&&AXUIElementCopyAttributeValue(e,kAXSizeAttribute,&v)==kAXErrorSuccess&&v){ok=AXValueGetValue(v,kAXValueTypeCGSize,s);CFRelease(v);}
    return ok;
}
static void describe(AXUIElementRef e, int depth, FILE* out){
    char role[64],title[256],desc[256],value[256]; str(e,kAXRoleAttribute,role,sizeof role); str(e,kAXTitleAttribute,title,sizeof title);
    str(e,kAXDescriptionAttribute,desc,sizeof desc); str(e,kAXValueAttribute,value,sizeof value);
    CGPoint p={0,0}; CGSize s={0,0}; const int f=frame(e,&p,&s);
    fprintf(out,"%*s%s",depth*2,"",role);
    if(title[0])fprintf(out," « %s »",title); if(desc[0]&&strcmp(desc,title))fprintf(out," (%s)",desc); if(value[0])fprintf(out," = %s",value);
    if(f)fprintf(out,"  @ %.0f,%.0f %.0fx%.0f",p.x,p.y,s.width,s.height);
    fprintf(out,"\n");
}
typedef void (*Visit)(AXUIElementRef, int, void*);
static void walk(AXUIElementRef e, int depth, int maxDepth, Visit visit, void* ctx){
    visit(e,depth,ctx); if(depth>=maxDepth)return;
    CFTypeRef kids=NULL; if(AXUIElementCopyAttributeValue(e,kAXChildrenAttribute,&kids)!=kAXErrorSuccess||!kids)return;
    for(CFIndex i=0;i<CFArrayGetCount(kids);++i)walk((AXUIElementRef)CFArrayGetValueAtIndex(kids,i),depth+1,maxDepth,visit,ctx);
    CFRelease(kids);
}
static void printVisit(AXUIElementRef e, int depth, void* ctx){ (void)ctx; describe(e,depth,stdout); }
struct Match { const char* text; int wanted, seen; AXUIElementRef found; int listAll; };
static void matchVisit(AXUIElementRef e, int depth, void* ctx){
    struct Match* m=ctx; char title[256],desc[256],value[256]; str(e,kAXTitleAttribute,title,sizeof title); str(e,kAXDescriptionAttribute,desc,sizeof desc); str(e,kAXValueAttribute,value,sizeof value);
    if(strstr(title,m->text)||strstr(desc,m->text)||strstr(value,m->text)){ ++m->seen; if(m->listAll)describe(e,depth,stdout); else if(m->seen==m->wanted&&!m->found){m->found=e;CFRetain(e);} }
}
static void walkAll(AXUIElementRef app, int maxDepth, Visit visit, void* ctx){
    CFTypeRef wins=NULL; if(AXUIElementCopyAttributeValue(app,kAXWindowsAttribute,&wins)==kAXErrorSuccess&&wins){ for(CFIndex i=0;i<CFArrayGetCount(wins);++i)walk((AXUIElementRef)CFArrayGetValueAtIndex(wins,i),0,maxDepth,visit,ctx); CFRelease(wins);} 
    walk(app,0,maxDepth,visit,ctx); }
static AXUIElementRef find(AXUIElementRef app, const char* text, int n){ struct Match m={text,n,0,NULL,0}; walkAll(app,40,matchVisit,&m); return m.found; }

int main(int argc,char**argv){
    if(argc<3){fprintf(stderr,"usage: gax APP commande …\n");return 2;}
    if(!AXIsProcessTrusted()){fprintf(stderr,"accessibilité non autorisée pour ce processus\n");return 3;}
    pid_t pid=findPid(argv[1]); if(!pid){fprintf(stderr,"application introuvable\n");return 1;}
    AXUIElementRef app=AXUIElementCreateApplication(pid); const char* cmd=argv[2];
    if(!strcmp(cmd,"attrs")){ CFArrayRef names=NULL; if(AXUIElementCopyAttributeNames(app,&names)==kAXErrorSuccess&&names){for(CFIndex i=0;i<CFArrayGetCount(names);++i){char t[64];CFStringGetCString(CFArrayGetValueAtIndex(names,i),t,sizeof t,kCFStringEncodingUTF8);printf("%s\n",t);}CFRelease(names);} return 0; }
    if(!strcmp(cmd,"windows")||!strcmp(cmd,"tree")){ // l'arbre part des fenêtres (kAXWindows), pas seulement des enfants de l'application
        CFTypeRef wins=NULL; AXError r=AXUIElementCopyAttributeValue(app,kAXWindowsAttribute,&wins);
        if(r!=kAXErrorSuccess||!wins){printf("kAXWindows : erreur %d\n",(int)r);}
        else { for(CFIndex i=0;i<CFArrayGetCount(wins);++i){ AXUIElementRef w=(AXUIElementRef)CFArrayGetValueAtIndex(wins,i); if(!strcmp(cmd,"windows"))describe(w,0,stdout); else walk(w,0,argc>3?atoi(argv[3]):40,printVisit,NULL);} CFRelease(wins); }
        return 0; }
    if(!strcmp(cmd,"find")){ struct Match m={argv[3],0,0,NULL,1}; walkAll(app,40,matchVisit,&m); if(!m.seen)printf("aucun élément « %s »\n",argv[3]); return 0; }
    if(!strcmp(cmd,"at")){ AXUIElementRef e=NULL; if(AXUIElementCopyElementAtPosition(app,(float)atof(argv[3]),(float)atof(argv[4]),&e)==kAXErrorSuccess&&e){describe(e,0,stdout);CFRelease(e);} else printf("rien sous ce point\n"); return 0; }
    const int idx=(!strcmp(cmd,"set")||!strcmp(cmd,"action"))?(argc>5?atoi(argv[5]):1):(!strcmp(cmd,"move")||!strcmp(cmd,"size"))?(argc>6?atoi(argv[6]):1):(argc>4?atoi(argv[4]):1);
    AXUIElementRef e=find(app,argv[3],idx);
    if(!e){fprintf(stderr,"élément introuvable : %s\n",argv[3]);return 1;}
    describe(e,0,stdout);
    { CGPoint p={0,0}; CGSize sz={0,0}; const char* gp=getenv("GHOST_POS"); if(gp&&frame(e,&p,&sz)){FILE* f=fopen(gp,"w"); if(f){fprintf(f,"%.0f %.0f\n",p.x+sz.width/2,p.y+sz.height/2);fclose(f);}} } // halo sur l'élément visé
    if(!strcmp(cmd,"actions")){ CFArrayRef names=NULL; if(AXUIElementCopyActionNames(e,&names)==kAXErrorSuccess&&names){for(CFIndex i=0;i<CFArrayGetCount(names);++i){char s[64];CFStringGetCString(CFArrayGetValueAtIndex(names,i),s,sizeof s,kCFStringEncodingUTF8);printf("  action %s\n",s);}CFRelease(names);} return 0; }
    if(!strcmp(cmd,"press")){ AXError r=AXUIElementPerformAction(e,kAXPressAction); printf("press → %d\n",(int)r); return r?1:0; }
    if(!strcmp(cmd,"action")){ CFStringRef a=CFStringCreateWithCString(NULL,argv[4],kCFStringEncodingUTF8); AXError r=AXUIElementPerformAction(e,a); printf("%s → %d\n",argv[4],(int)r); return r?1:0; }
    if(!strcmp(cmd,"close")){ // bouton de fermeture de la fenêtre (kAXCloseButton)
        CFTypeRef btn=NULL; if(AXUIElementCopyAttributeValue(e,kAXCloseButtonAttribute,&btn)!=kAXErrorSuccess||!btn){printf("pas de bouton de fermeture\n");return 1;}
        AXError r=AXUIElementPerformAction((AXUIElementRef)btn,kAXPressAction); CFRelease(btn); printf("close → %d\n",(int)r); return r?1:0; }
    if(!strcmp(cmd,"move")||!strcmp(cmd,"size")){ // déplacer / redimensionner une fenêtre (kAXPosition / kAXSize), y compris vers un autre écran
        CGPoint p=CGPointMake(atof(argv[4]),atof(argv[5])); CGSize sz=CGSizeMake(atof(argv[4]),atof(argv[5]));
        AXValueRef v=!strcmp(cmd,"move")?AXValueCreate(kAXValueTypeCGPoint,&p):AXValueCreate(kAXValueTypeCGSize,&sz);
        AXError r=AXUIElementSetAttributeValue(e,!strcmp(cmd,"move")?kAXPositionAttribute:kAXSizeAttribute,v); CFRelease(v); printf("%s → %d\n",cmd,(int)r); return r?1:0; }
    if(!strcmp(cmd,"set")){ const char* v=argv[4]; char* end=NULL; double d=strtod(v,&end); CFTypeRef val; if(end&&*end==0&&v[0]){val=CFNumberCreate(NULL,kCFNumberDoubleType,&d);} else val=CFStringCreateWithCString(NULL,v,kCFStringEncodingUTF8);
        AXError r=AXUIElementSetAttributeValue(e,kAXValueAttribute,val); printf("set → %d\n",(int)r); return r?1:0; }
    fprintf(stderr,"commande inconnue\n"); return 2;
}
