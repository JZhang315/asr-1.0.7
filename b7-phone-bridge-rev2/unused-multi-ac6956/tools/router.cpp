// Two-layer negotiated-congestion maze router for this board (0.1 mm grid).
#include <cstdio>
#include <vector>
#include <queue>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <chrono>
using namespace std;
int W,H,NN; const int C=5; // classes: 0 signal 1 power 2 line 3 via 4 line via
double HW[C]={.065,.175,.25,.25,.4};
struct Pad{int net,lay;vector<int> cells;}; vector<int> cls; vector<vector<Pad>> pads;
vector<short> own[C][2]; vector<short> occ[C][2]; vector<float> hist[2];
struct Path{vector<int> n;}; // node = lay*W*H+cell
vector<vector<Path>> routes; vector<vector<int>> stamp[C][2];
static vector<pair<int,int>> disc[C][C];
int main(int c,char**v){
  FILE*f=fopen(v[1],"r"); double tlim=atof(v[3]); unsigned seed=c>4?atoi(v[4]):1;
  if(fscanf(f,"%d %d %d",&W,&H,&NN)!=3) return 1; int A=W*H; cls.resize(NN+1); pads.resize(NN+1); routes.resize(NN+1);
  for(int i=1;i<=NN;i++) if(fscanf(f,"%d",&cls[i])!=1) return 1;
  for(int k=0;k<C;k++) for(int l=0;l<2;l++){ own[k][l].assign(A,0); occ[k][l].assign(A,0); stamp[k][l].resize(NN+1); for(int i=0;i<A;i++){int x; if(fscanf(f,"%d",&x)!=1) return 1; own[k][l][i]=x;} }
  int np; if(fscanf(f,"%d",&np)!=1) return 1; while(np--){Pad p;int m; if(fscanf(f,"%d %d %d",&p.net,&p.lay,&m)!=3) return 1; p.cells.resize(m); for(int&x:p.cells) if(fscanf(f,"%d",&x)!=1) return 1; pads[p.net].push_back(p);}
  fclose(f); for(auto&h:hist) h.assign(A,0);
  double CL[C]={.11,.11,.5,.11,.5};
  for(int a=0;a<C;a++)for(int b=0;b<C;b++){double r=HW[a]+HW[b]+max(CL[a],CL[b])+.015; int R=ceil(r*10); for(int y=-R;y<=R;y++)for(int x=-R;x<=R;x++) if(hypot(x,y)*.1<r) disc[a][b].push_back({x,y});}
  vector<float> g(2*A); vector<int> from(2*A),mark(2*A,0); int stampid=0; vector<char> inT(2*A,0);
  auto t0=chrono::steady_clock::now(); auto el=[&]{return chrono::duration<double>(chrono::steady_clock::now()-t0).count();};
  auto viaC=[&](int n){return cls[n]==2?4:3;};
  auto rip=[&](int n){ for(int k=0;k<C;k++)for(int l=0;l<2;l++){for(int i:stamp[k][l][n]) occ[k][l][i]--; stamp[k][l][n].clear();} routes[n].clear();};
  vector<int> seen(A,0); int sm=0; auto isline=[](int k){return k==2||k==4;};
  auto put=[&](int n){ for(int k=0;k<C;k++){ if(isline(k)!=(cls[n]==2)) continue; for(int l=0;l<2;l++){ vector<int>&s=stamp[k][l][n]; s.clear(); ++sm;
      for(auto&p:routes[n]) for(size_t i=0;i<p.n.size();i++){int q=p.n[i],ql=q/A,qc=q%A; bool via=(i&&p.n[i-1]/A!=ql)||(i+1<p.n.size()&&p.n[i+1]/A!=ql); int X0=qc%W,Y0=qc/W;
        auto add=[&](int kk){for(auto&d:disc[kk][k]){int x=X0+d.first,y=Y0+d.second; if(x>=0&&y>=0&&x<W&&y<H){int z=y*W+x; if(seen[z]!=sm){seen[z]=sm;s.push_back(z);occ[k][l][z]++;}}}};
        if(ql==l) add(cls[n]); if(via) add(viaC(n)); } } } };
  double pf=.6; int fails=0; vector<char> open_(NN+1,0); vector<int> openpad(NN+1,-1);
  int bx0=0,bx1=0,by0=0,by1=0; auto route=[&](int n,int mg)->bool{ bx0=W;bx1=0;by0=H;by1=0; for(auto&pp:pads[n]) for(int c0:pp.cells){bx0=min(bx0,c0%W);bx1=max(bx1,c0%W);by0=min(by0,c0/W);by1=max(by1,c0/W);} bx0=max(0,bx0-mg);by0=max(0,by0-mg);bx1=min(W-1,bx1+mg);by1=min(H-1,by1+mg); int k=cls[n],vk=viaC(n); auto&P=pads[n]; int m=P.size(); vector<char> done(m,0); vector<int> tree; bool ok=true;
    auto addpad=[&](int i){done[i]=1; for(int c0:P[i].cells) for(int l=0;l<2;l++) if(P[i].lay==2||P[i].lay==l){int q=l*A+c0; if(!inT[q]){inT[q]=1;tree.push_back(q);}}};
    addpad(0);
    for(;;){ bool all=true; for(char d:done) all&=d; if(all) break; ++stampid;
      vector<char>*tg=nullptr; static vector<int> tmark; if(tmark.empty()) tmark.assign(2*A,-1); vector<int> tl; int x0=W,x1=0,y0=H,y1=0;
      for(int i=0;i<m;i++) if(!done[i]) for(int c0:P[i].cells) for(int l=0;l<2;l++) if(P[i].lay==2||P[i].lay==l){tmark[l*A+c0]=i; tl.push_back(l*A+c0); x0=min(x0,c0%W);x1=max(x1,c0%W);y0=min(y0,c0/W);y1=max(y1,c0/W);}
      (void)tg; auto hh=[&](int c0){int x=c0%W,y=c0/W; double dx=max({x0-x,0,x-x1}),dy=max({y0-y,0,y-y1}); return (float)(1.2*(max(dx,dy)+.414*min(dx,dy)));};
      static vector<vector<int>> BQ; size_t bp=1u<<30,bn=0; auto push=[&](float fv,int q){size_t z=(size_t)(fv*4); if(z>=BQ.size()) BQ.resize(z+1024); BQ[z].push_back(q); if(z<bp) bp=z; bn++;}; for(int q:tree){g[q]=0;from[q]=-1;mark[q]=stampid; push(hh(q%A),q);}
      int hit=-1; while(bn){ while(BQ[bp].empty()) bp++; int q=BQ[bp].back(); BQ[bp].pop_back(); bn--; int l=q/A,c0=q%A; if((size_t)((g[q]+hh(c0))*4)<bp) continue; if(tmark[q]>=0){hit=q;break;} int x=c0%W,y=c0/W;
        for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++) if(dx||dy){int X=x+dx,Y=y+dy; if(X<bx0||Y<by0||X>bx1||Y>by1) continue; int d=Y*W+X; short o=own[k][l][d]; if(o&&o!=n) continue; float st=(dx&&dy)?1.414f:1.f; float cst=st*(1+hist[l][d]+pf*occ[k][l][d]+(l==1?.25f:0)); int r=l*A+d; float ng=g[q]+cst; if(mark[r]!=stampid||ng<g[r]-1e-4){mark[r]=stampid;g[r]=ng;from[r]=q;push(ng+hh(d),r});}}
        { int r=(1-l)*A+c0; bool b=false; for(int L=0;L<2;L++){short o=own[vk][L][c0]; if(o&&o!=n) b=true; o=own[k][L][c0]; if(o&&o!=n) b=true;} if(!b){float ng=g[q]+14*(1+hist[0][c0]+hist[1][c0])+pf*8*(occ[vk][0][c0]+occ[vk][1][c0]); if(mark[r]!=stampid||ng<g[r]-1e-4){mark[r]=stampid;g[r]=ng;from[r]=q;push(ng+hh(c0),r});}} } }
      for(size_t z=bp;bn&&z<BQ.size();z++){bn-=BQ[z].size();BQ[z].clear();} if(hit<0){ok=false; for(int i=0;i<m;i++) if(!done[i]){openpad[n]=i;break;} for(int q:tl) tmark[q]=-1; break;}
      Path p; for(int q=hit;q>=0;q=from[q]) p.n.push_back(q); int pi=tmark[hit]; for(int q:tl) tmark[q]=-1; for(int q:p.n) if(!inT[q]){inT[q]=1;tree.push_back(q);} routes[n].push_back(p); addpad(pi); }
    for(int q:tree) inT[q]=0; return ok; };
  auto conflicts=[&](int n){int s=0; for(auto&p:routes[n]) for(size_t i=0;i<p.n.size();i++){int q=p.n[i],l=q/A,c0=q%A; if(occ[cls[n]][l][c0]>1){s++;hist[l][c0]+=.25f;} if(i&&p.n[i-1]/A!=l) for(int L=0;L<2;L++) if(occ[viaC(n)][L][c0]>1){s++;hist[L][c0]+=.25f;}} return s;};
  vector<int> ord; for(int i=1;i<=NN;i++) if(pads[i].size()>1&&cls[i]>=0) ord.push_back(i); srand(seed); random_shuffle(ord.begin(),ord.end(),[](int n){return rand()%n;});
  stable_sort(ord.begin(),ord.end(),[&](int a,int b){return pads[a].size()<pads[b].size();});
  int it=0,bad=0; for(;it<400&&el()<tlim;it++){ bad=0;fails=0; vector<int> todo; if(it==0) todo=ord; else for(int n:ord) if(conflicts(n)||open_[n]) todo.push_back(n); if(it&&todo.empty()) break; bad=todo.size();
    if(it) for(size_t i=todo.size();i>1;i--) swap(todo[i-1],todo[rand()%i]);
    for(int n:todo){rip(n); open_[n]=!route(n,40+it*3); if(open_[n]){rip(n); open_[n]=!route(n,9999);} put(n);} pf=min(pf*1.18,80.); }
  for(int n:ord) if(open_[n]){fails++; auto&P=pads[n][openpad[n]]; int q=P.cells[P.cells.size()/2]; fprintf(stderr,"no path net %d at %.1f,%.1f\n",n,(q%W)*.1,(q/W)*.1);}
  { int shown=0; for(int n:ord) for(auto&p:routes[n]) for(int q:p.n) if(shown<8&&occ[cls[n]][q/A][q%A]>1){fprintf(stderr,"conflict net %d layer %d at %.1f,%.1f\n",n,q/A,(q%A%W)*.1,(q%A/W)*.1); shown++; break;} }
  fprintf(stderr,"iterations %d conflicted nets %d no-path %d time %.1fs\n",it,(int)count_if(ord.begin(),ord.end(),[&](int n){return conflicts(n)>0;}),fails,el());
  FILE*o=fopen(v[2],"w"); for(int n:ord) for(auto&p:routes[n]){fprintf(o,"%d",n); for(int q:p.n) fprintf(o," %d,%d,%d",q/A,q%A%W,q%A/W); fprintf(o,"\n");} fclose(o); return 0; }
