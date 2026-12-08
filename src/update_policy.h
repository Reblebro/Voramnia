#ifndef VORAMNIA_UPDATE_POLICY_H
#define VORAMNIA_UPDATE_POLICY_H
/* Policy preflight, not an authentication mechanism or an installer.
   A future privileged update service must establish caller authority and
   independently verify evidence, bind it to a specific artifact, and enforce
   this decision again at the operation boundary. Untrusted callers must not
   be allowed to supply these facts. No automatic operation is authorized. */
enum update_operation { UPDATE_CHECK, UPDATE_DOWNLOAD, UPDATE_INSTALL, UPDATE_ACTIVATE, UPDATE_ROLLBACK, UPDATE_OPERATION_COUNT };
enum update_origin { UPDATE_OWNER_LOCAL, UPDATE_BACKGROUND, UPDATE_NODE };
enum update_decision { UPDATE_IDLE, UPDATE_DENIED, UPDATE_UNAVAILABLE, UPDATE_NOT_READY, UPDATE_ALLOWED };
enum update_evidence {
 UPDATE_MANIFEST_VERIFIED=1u<<0,
 UPDATE_ARTIFACT_VERIFIED=1u<<1,
 UPDATE_RECOVERY_READY=1u<<2,
 UPDATE_INSTALL_COMMITTED=1u<<3,
 UPDATE_ROLLBACK_VERIFIED=1u<<4
};
#define UPDATE_SERVICE(op) (1u<<(unsigned)(op))
static inline enum update_decision update_gate(enum update_operation op,enum update_origin origin,unsigned services,unsigned evidence){
 if((unsigned)op>=UPDATE_OPERATION_COUNT||origin!=UPDATE_OWNER_LOCAL)return UPDATE_DENIED;
 if(!(services&UPDATE_SERVICE(op)))return UPDATE_UNAVAILABLE;
 unsigned required=0;
 switch(op){
 case UPDATE_CHECK:break;
 case UPDATE_DOWNLOAD:required=UPDATE_MANIFEST_VERIFIED;break;
 case UPDATE_INSTALL:required=UPDATE_MANIFEST_VERIFIED|UPDATE_ARTIFACT_VERIFIED|UPDATE_RECOVERY_READY;break;
 case UPDATE_ACTIVATE:required=UPDATE_MANIFEST_VERIFIED|UPDATE_ARTIFACT_VERIFIED|UPDATE_RECOVERY_READY|UPDATE_INSTALL_COMMITTED;break;
 case UPDATE_ROLLBACK:required=UPDATE_ROLLBACK_VERIFIED;break;
 default:return UPDATE_DENIED;
 }
 return (evidence&required)==required?UPDATE_ALLOWED:UPDATE_NOT_READY;
}
#endif
