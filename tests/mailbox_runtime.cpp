#include "../src/runtime_snapshot.cpp"
#include <cstdlib>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL mailbox %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(){
 RuntimeSnapshotMailbox box;box.begin();RuntimeSnapshot state,read;CHECK(!box.read(read));box.publish(state);
 FishCommand a,b;a.requestId=1;a.revision=3;a.index=1;CHECK(box.queueFish(a)&&box.fishBusy());CHECK(!box.queueFish(a));
 CHECK(box.takeFish(b)&&b.index==1&&b.requestId==1);CHECK(box.fishBusy());box.publish(state);CHECK(box.fishBusy());
 state.fishRequestId=1;state.fishResult=1;box.publish(state);CHECK(!box.fishBusy()&&box.read(read)&&read.fishResult==1);
 a.requestId=2;CHECK(box.queueFish(a));box.publish(state);CHECK(box.fishBusy()); // Old completion cannot release a NEW queued command.
 CHECK(!box.queueFish(a));CHECK(box.takeFish(b)&&b.requestId==2);state.fishRequestId=2;box.publish(state);CHECK(!box.fishBusy());
 CHECK(!box.takeFish(b));puts("PASS actual single-owner fish mailbox: bounded queue, busy until completion publication, old snapshot cannot unlock a new command");
}
