import unittest
from psp.tests import test_geometry_probe as helper

class RetainedListTests(unittest.TestCase):
    compile_run=helper.GeometryProbeTests.compile_run
    def test_inline_data_relocation_and_unsafe_reference_rejection(self):
        self.compile_run(r'''
#include <assert.h>
#include "ge_retained_list.h"
int main(void){
 unsigned in[]={0x10080000,0x08010018,0x0b000000,0x00000000,0x09000000,0xffffffff,
  0x10080000,0x01010008,0x10080000,0x0201000c,0x04030003,0x10080000,0x0a020000};
 unsigned out[32],copy[32];memcpy(copy,in,sizeof in);
 unsigned n=ge_retained_copy(out,sizeof out,in,sizeof in,0x49030000,0x48010000,0x8000000,0x20000);
 assert(n==sizeof in+4 && !memcmp(copy,in,sizeof in));
 assert(out[0]==0x10090000 && out[1]==0x08030018 && out[2]==in[2] && out[5]==in[5]);
 assert(out[6]==0x10090000 && out[7]==0x01030008 && out[8]==0x10090000 && out[9]==0x0203000c);
 assert(out[11]==in[11] && out[12]==in[12] && out[13]==0x0b000000);
 assert(!ge_retained_copy(out,sizeof in,in,sizeof in,0x9030000,0x8010000,0x8000000,0x20000));
 assert(!ge_retained_copy(out,sizeof out,in,sizeof in,0x9030004,0x8010000,0x8000000,0x20000));
 /* No dangling reference to an earlier transient allocation. */
 in[7]=0x01000040;
 assert(!ge_retained_copy(out,sizeof out,in,sizeof in,0x9030000,0x8010000,0x8000000,0x20000));
 memcpy(in,copy,sizeof in);in[1]=0x08010000; /* backwards jump */
 assert(!ge_retained_copy(out,sizeof out,in,sizeof in,0x9030000,0x8010000,0x8000000,0x20000));
 memcpy(in,copy,sizeof in);in[12]=0x0a010000; /* recursive/internal CALL */
 assert(!ge_retained_copy(out,sizeof out,in,sizeof in,0x9030000,0x8010000,0x8000000,0x20000));
 memcpy(in,copy,sizeof in);in[8]=0; /* shared BASE after relocated VADDR */
 assert(!ge_retained_copy(out,sizeof out,in,sizeof in,0x9030000,0x8010000,0x8000000,0x20000));
 memcpy(in,copy,sizeof in);in[8]=0;in[9]=0x02020000; /* external address inherits changed BASE */
 assert(!ge_retained_copy(out,sizeof out,in,sizeof in,0x9030000,0x8010000,0x8000000,0x20000));
 unsigned endjump[]={0x10080000,0x08010008};
 assert(ge_retained_copy(out,sizeof out,endjump,sizeof endjump,0x9030000,0x8010000,0x8000000,0x20000)==12);
 assert(out[1]==0x08030008 && out[2]==0x0b000000);
 for(unsigned command=0x09;command<=0x13;command++){
  if(command==0x0a || command==0x0d || command==0x10 || command==0x11 || command==0x12)continue;
  unsigned bad=command<<24;
  assert(!ge_retained_copy(out,sizeof out,&bad,4,0x9030000,0x8010000,0x8000000,0x20000));
 }
}
''',[])
