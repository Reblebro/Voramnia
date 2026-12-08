#include <assert.h>
#include <stdio.h>
#include "update_policy.h"
int main(void){
 const unsigned all=(1u<<UPDATE_OPERATION_COUNT)-1;
 const unsigned required[]={0,UPDATE_MANIFEST_VERIFIED,UPDATE_MANIFEST_VERIFIED|UPDATE_ARTIFACT_VERIFIED|UPDATE_RECOVERY_READY,UPDATE_MANIFEST_VERIFIED|UPDATE_ARTIFACT_VERIFIED|UPDATE_RECOVERY_READY|UPDATE_INSTALL_COMMITTED,UPDATE_ROLLBACK_VERIFIED};
 unsigned cases=0;
 for(unsigned op=0;op<UPDATE_OPERATION_COUNT;op++){
  for(unsigned origin=0;origin<3;origin++){
   for(unsigned services=0;services<=all;services++){
    for(unsigned evidence=0;evidence<32;evidence++){
     enum update_decision want=UPDATE_DENIED;
     if(origin==UPDATE_OWNER_LOCAL){
      if(!(services&(1u<<op)))want=UPDATE_UNAVAILABLE;
      else if((evidence&required[op])!=required[op])want=UPDATE_NOT_READY;
      else want=UPDATE_ALLOWED;
     }
     assert(update_gate((enum update_operation)op,(enum update_origin)origin,services,evidence)==want);
     cases++;
    }
   }
  }
 }
 assert(update_gate((enum update_operation)-1,UPDATE_OWNER_LOCAL,all,31)==UPDATE_DENIED);
 assert(update_gate(UPDATE_OPERATION_COUNT,UPDATE_OWNER_LOCAL,all,31)==UPDATE_DENIED);
 assert(update_gate(UPDATE_CHECK,(enum update_origin)99,all,31)==UPDATE_DENIED);
 assert(update_gate(UPDATE_ACTIVATE,UPDATE_OWNER_LOCAL,all,UPDATE_INSTALL_COMMITTED)==UPDATE_NOT_READY);
 assert(update_gate(UPDATE_ROLLBACK,UPDATE_OWNER_LOCAL,all,UPDATE_ROLLBACK_VERIFIED)==UPDATE_ALLOWED);
 printf("PASS: %u combinations of owner origin, operation, available services and prerequisite evidence; invalid requests rejected.\n",cases);
}
