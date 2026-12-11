/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "version_parse.h"
int target_sscanf(const char *,const char *,...);
int main(void)
{
    uint32_t v[4];unsigned a,b,c,rc;char tail;
    assert(sscanf("1.0.0-rc12","%u.%u.%u-rc%u%c",&a,&b,&c,&rc,&tail)==4);
    /* Exact production target scanner, not a host sscanf substitute. */
    assert(target_sscanf("1.0.0-rc12","%u.%u.%u-rc%u%c",&a,&b,&c,&rc,&tail)==3);
    assert(target_sscanf("1.0.0-rc15","%u.%u.%u-rc%u%c",&a,&b,&c,&rc,&tail)==3);
    assert(!pinsys_version_parse("1.0.0-rc12",v)&&v[3]==12);
    assert(!pinsys_version_parse("1.0.0-rc15",v)&&v[3]==15);
    assert(!pinsys_version_parse("1.0.0",v)&&v[3]==UINT32_MAX);
    assert(!pinsys_version_parse("0.0.0-rc0",v)&&v[3]==0);
    assert(!pinsys_version_parse("4294967295.0.0",v)&&v[0]==UINT32_MAX);
    assert(!pinsys_version_parse("1.0.0-rc4294967294",v)&&v[3]==UINT32_MAX-1);
    const char *bad[]={"","1","1.0","1.0.0.","1.0.0-","1.0.0-r","1.0.0-rc","1.0.0-rc-12","1.0.0-rc+12","1.0.0-rc12x","1.0.0-RC12","1.0.0-beta1","1.0.0+build"," 1.0.0","1.0.0 ","1.0.0\n","+1.0.0","-1.0.0","1.-0.0","1.0.+0","01.0.0","1.00.0","1.0.00","1.0.0-rc012","4294967296.0.0","1.4294967296.0","1.0.4294967296","1.0.0-rc4294967295","1.0.0-rc4294967296","9999999999999999999999999.0.0","1.0.0--rc12"};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        for(unsigned j=0;j<4;j++)v[j]=77;
        assert(pinsys_version_parse(bad[i],v)<0);
        for(unsigned j=0;j<4;j++)assert(v[j]==77);
        assert(!pinsys_sdk_minimum_ok(bad[i]));
    }
    assert(pinsys_version_parse(0,v)<0&&pinsys_version_parse("1.0.0",0)<0);
    assert(pinsys_sdk_minimum_ok("1.0.0-rc12"));
    assert(pinsys_sdk_minimum_ok("1.0.0-rc15"));
    /* rc16 (Vulkan): this SDK accepts packages that need it, and nothing newer. */
    assert(pinsys_sdk_minimum_ok("1.0.0-rc16"));
    /* rc17 (live view, store bridges, pgl effects): the same rule one step on. */
    assert(pinsys_sdk_minimum_ok("1.0.0-rc17"));
    assert(!pinsys_sdk_minimum_ok("1.0.0-rc18"));
    assert(!pinsys_sdk_minimum_ok("1.0.0")); /* explicit release minimum stays strict */
    assert(!pinsys_sdk_minimum_ok("1.0.1-rc1"));
    assert(!pinsys_sdk_minimum_ok("2.0.0"));
    assert(pinsys_version_at_most("1.0.0-rc15","1.0.0"));
    assert(pinsys_version_at_most("1.0.0","1.0.0"));
    assert(!pinsys_version_at_most("1.0.0","1.0.0-rc15"));
    for(unsigned i=0;i<10000;i++){
        char text[80];uint32_t x=i*429497u,y=i/19,z=i%139;
        snprintf(text,sizeof text,"%u.%u.%u-rc%u",x,y,z,i);
        assert(!pinsys_version_parse(text,v)&&v[0]==x&&v[1]==y&&v[2]==z&&v[3]==i);
    }
    uint32_t seed=73;
    for(unsigned i=0;i<50000;i++){
        char text[65];unsigned n=i%65;
        for(unsigned j=0;j<n;j++){seed=1664525u*seed+1013904223u;text[j]=(char)(1u+(seed%255u));}text[n]=0;
        (void)pinsys_version_parse(text,v);
    }
    puts("target vscan rc12/rc15 failure reproduced; strict shared parser, comparisons, overflow and 60000 generated cases PASS");
    return 0;
}
