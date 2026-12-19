/* Standalone probe mirroring xr_init: dlopen host loader, CreateInstance, GetSystem, EnumVCT. */
#include "xr/openxr.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    const char *env = getenv("XR_RUNTIME_JSON");
    printf("XR_RUNTIME_JSON=%s\n", env?env:"(unset)"); fflush(stdout);
    void *h = dlopen("libopenxr_loader.so.1", RTLD_LAZY);
    if (!h) { printf("dlopen: %s\n", dlerror()); return 1; }
    PFN_xrGetInstanceProcAddr gipa = (PFN_xrGetInstanceProcAddr)dlsym(h,"xrGetInstanceProcAddr");
    PFN_xrCreateInstance      ci   = (PFN_xrCreateInstance)dlsym(h,"xrCreateInstance");
    if (!gipa || !ci) { printf("dlsym missing\n"); return 1; }
    XrInstanceCreateInfo ic = {0};
    ic.type = XR_TYPE_INSTANCE_CREATE_INFO;
    strncpy(ic.applicationInfo.engineName,      "Voldorium", sizeof ic.applicationInfo.engineName);
    strncpy(ic.applicationInfo.applicationName, "Voldorium", sizeof ic.applicationInfo.applicationName);
    ic.applicationInfo.applicationVersion = 1<<14;   /* XR_MAKE_VERSION(1,0,0) */
    ic.applicationInfo.engineVersion      = 1<<14;
    ic.applicationInfo.apiVersion         = XR_MAKE_VERSION(1,0,0);
    XrInstance inst; XrSystemId sys;
    printf("CreateInstance...\n"); fflush(stdout);
    XrResult r = ci(&ic,&inst);
    const char *rs="?"; switch(r){case XR_SUCCESS:rs="SUCCESS";break;case -1:rs="SPEC_INSTANCE";break;case -2:rs="GENERIC";break;}
    printf("  -> %d (%s) inst=%llu\n",(int)r,rs,(unsigned long long)inst); fflush(stdout);
    if (r != XR_SUCCESS) return 1;
    PFN_xrVoidFunction f1=NULL,f2=NULL;
    gipa(inst,"xrGetSystem",&f1);
    gipa(inst,"xrEnumerateViewConfigurations",&f2);
    PFN_xrGetSystem gs=(PFN_xrGetSystem)f1;
    PFN_xrEnumerateViewConfigurations ev=(PFN_xrEnumerateViewConfigurations)f2;
    XrSystemGetInfo si = {0};
    si.type = XR_TYPE_SYSTEM_GET_INFO;
    si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    r = gs(inst,&si,&sys);
    printf("  GetSystem -> %d sys=%llu\n",(int)r,(unsigned long long)sys); fflush(stdout);
    if (r != XR_SUCCESS) return 2;
    XrViewConfigurationType vc[8]; uint32_t n=4;
    r = ev(inst,sys,4,&n,vc);
    printf("  EnumVCT -> %d n=%u types=[%u,%u,%u,%u]\n",(int)r,n,vc[0],vc[1],vc[2],vc[3]);
    return 0;
}
