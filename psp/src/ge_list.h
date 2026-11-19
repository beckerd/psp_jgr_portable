#ifndef JGR_GE_LIST_H
#define JGR_GE_LIST_H
/* Installed PSPSDK guInternal.h list prefix, verified against Start,
   CheckList, BoneMatrix and SetMatrix disassembly. */
typedef struct {unsigned *start,*current;int parent_context;} JgrGuList;
extern JgrGuList *gu_list;
/* BASE, IADDR, consecutive PRIM words and a final RET make one resident
   list. The count lets diagnostics expand the same runs independently. */
typedef struct {unsigned count,index_base,index_address,primitives[];} GeIndexRuns;
#endif
