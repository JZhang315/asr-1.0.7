// Simulated annealing placement of the free parts. Input: place.py. Output: x y rot for every free part.
#include <cstdio>
#include <vector>
#include <cmath>
#include <algorithm>
#include <random>
#include <array>
#include <ctime>
using namespace std;
struct Pad{int net;double x,y;}; struct It{double x0,y0,x1,y1,m;vector<Pad>p;double x,y;int r;bool fr;};
int N,NN; vector<It> I; vector<double> W; vector<vector<pair<int,int>>> net; struct Pr{int a,pa,b,pb;double w;}; vector<Pr> P; vector<vector<int>> prOf, netOf; double B[4]; vector<array<double,4>> K;
static void rot(double x,double y,int r,double&a,double&b){ if(r==0){a=x;b=y;} else if(r==1){a=y;b=-x;} else if(r==2){a=-x;b=-y;} else {a=-y;b=x;} }
static void box(const It&t,double*o){ double a,b,c,d; rot(t.x0,t.y0,t.r,a,b); rot(t.x1,t.y1,t.r,c,d); o[0]=t.x+min(a,c)-t.m;o[1]=t.y+min(b,d)-t.m;o[2]=t.x+max(a,c)+t.m;o[3]=t.y+max(b,d)+t.m; }
static double ov(const double*a,const double*b){ double w=min(a[2],b[2])-max(a[0],b[0]),h=min(a[3],b[3])-max(a[1],b[1]); return w>0&&h>0? w*h+.3*min(w,h):0; }
vector<array<double,4>> bx;
double partCost(int i){ double c=0; auto&b=bx[i]; for(int j=0;j<N;j++) if(j!=i) c+=ov(b.data(),bx[j].data()); for(auto&k:K) c+=ov(b.data(),k.data());
  double o=max(0.,B[0]-b[0])+max(0.,B[1]-b[1])+max(0.,b[2]-B[2])+max(0.,b[3]-B[3]); return c+3*o; }
static void pp(int i,int k,double&x,double&y){ rot(I[i].p[k].x,I[i].p[k].y,I[i].r,x,y); x+=I[i].x;y+=I[i].y; }
double netCost(int n){ double a=1e9,b=1e9,c=-1e9,d=-1e9,x,y; for(auto&q:net[n]){pp(q.first,q.second,x,y);a=min(a,x);b=min(b,y);c=max(c,x);d=max(d,y);} return net[n].size()<2?0:W[n]*(c-a+d-b); }
double prCost(int k){ auto&q=P[k]; double x,y,u,v; pp(q.a,q.pa,x,y); pp(q.b,q.pb,u,v); return q.w*(fabs(x-u)+fabs(y-v)); }
// crossings of the straight connections of small nets: every crossing costs CX mm
double CX=2.2; vector<char> small_; struct Sg{double x0,y0,x1,y1;};
static int segs(int n,Sg*s){ auto&q=net[n]; int m=q.size(); double x[4],y[4]; if(m<2||m>4) return 0; for(int i=0;i<m;i++) pp(q[i].first,q[i].second,x[i],y[i]);
  bool in[4]={1,0,0,0}; int k=0; for(int t=1;t<m;t++){ double b=1e9; int bi=0,bj=0; for(int i=0;i<m;i++) if(in[i]) for(int j=0;j<m;j++) if(!in[j]){ double d=hypot(x[i]-x[j],y[i]-y[j]); if(d<b){b=d;bi=i;bj=j;} } in[bj]=1; s[k++]={x[bi],y[bi],x[bj],y[bj]}; } return k; }
static bool crs(const Sg&a,const Sg&b){ if(max(a.x0,a.x1)<min(b.x0,b.x1)||max(b.x0,b.x1)<min(a.x0,a.x1)||max(a.y0,a.y1)<min(b.y0,b.y1)||max(b.y0,b.y1)<min(a.y0,a.y1)) return false;
  auto o=[](double ax,double ay,double bx,double by,double cx,double cy){return (bx-ax)*(cy-ay)-(by-ay)*(cx-ax);}; return o(a.x0,a.y0,a.x1,a.y1,b.x0,b.y0)*o(a.x0,a.y0,a.x1,a.y1,b.x1,b.y1)<0&&o(b.x0,b.y0,b.x1,b.y1,a.x0,a.y0)*o(b.x0,b.y0,b.x1,b.y1,a.x1,a.y1)<0; }
double crossCost(const vector<int>&L){ static vector<Sg> all; static vector<int> own; all.clear(); own.clear(); Sg s[4]; int nn=net.size(); double c=0; static vector<char> inL; inL.assign(nn,0); for(int n:L) if(n>=0&&small_[n]) inL[n]=1;
  for(int n=0;n<nn;n++) if(small_[n]){ int k=segs(n,s); for(int i=0;i<k;i++){all.push_back(s[i]);own.push_back(n);} }
  for(size_t i=0;i<all.size();i++) if(inL[own[i]]) for(size_t j=0;j<all.size();j++) if(own[j]!=own[i]&&(!inL[own[j]]||own[j]>own[i])&&crs(all[i],all[j])) c+=CX; return c; }
int main(int c,char**v){ FILE*f=fopen(v[1],"r"); double tl=atof(v[3]); int seed=atoi(v[4]); int nk,np; if(fscanf(f,"%d %d %lf %lf %lf %lf",&N,&NN,B,B+1,B+2,B+3)!=6) return 1; W.resize(NN); for(auto&w:W) if(fscanf(f,"%lf",&w)!=1) return 1; I.resize(N); net.resize(NN); netOf.resize(N); prOf.resize(N);
  for(int i=0;i<N;i++){ auto&t=I[i]; int fr,m; if(fscanf(f,"%d %lf %lf %d %lf %lf %lf %lf %lf %d",&fr,&t.x,&t.y,&t.r,&t.x0,&t.y0,&t.x1,&t.y1,&t.m,&m)!=10) return 1; t.fr=fr; t.p.resize(m); for(int k=0;k<m;k++){ if(fscanf(f,"%d %lf %lf",&t.p[k].net,&t.p[k].x,&t.p[k].y)!=3) return 1; if(t.p[k].net>=0){net[t.p[k].net].push_back({i,k}); netOf[i].push_back(t.p[k].net);} } sort(netOf[i].begin(),netOf[i].end()); netOf[i].erase(unique(netOf[i].begin(),netOf[i].end()),netOf[i].end()); }
  if(fscanf(f,"%d",&nk)!=1) return 1; K.resize(nk); for(auto&k:K) for(double&z:k) if(fscanf(f,"%lf",&z)!=1) return 1;
  if(fscanf(f,"%d",&np)!=1) return 1; P.resize(np); for(int k=0;k<np;k++){auto&q=P[k]; if(fscanf(f,"%d %d %d %d %lf",&q.a,&q.pa,&q.b,&q.pb,&q.w)!=5) return 1; prOf[q.a].push_back(k); prOf[q.b].push_back(k);} int fi,nf; vector<pair<int,vector<int>>> FX; if(fscanf(f,"%d %d",&fi,&nf)!=2) return 1; for(int k=0;k<nf;k++){int pd,m; if(fscanf(f,"%d %d",&pd,&m)!=2) return 1; vector<int> a(m); for(int&z:a) if(fscanf(f,"%d",&z)!=1) return 1; FX.push_back({pd,a});} fclose(f);
  mt19937 g(seed); auto U=[&](double a,double b){return uniform_real_distribution<double>(a,b)(g);}; vector<int> fr; for(int i=0;i<N;i++) if(I[i].fr) fr.push_back(i);
  for(int i:fr){ if(I[i].y>B[3]||seed%2){ I[i].x=U(2,B[2]-2); I[i].y=U(9,B[3]-2); I[i].r=g()%4; } } bx.resize(N); for(int i=0;i<N;i++) box(I[i],bx[i].data());
  small_.assign(NN,0); for(int n=0;n<NN;n++) small_[n]=W[n]>=.55&&net[n].size()>=2&&net[n].size()<=4; bool cr=false;
  auto local=[&](int i,double wo){ double s=wo*partCost(i); for(int n:netOf[i]) s+=netCost(n); for(int k:prOf[i]) s+=prCost(k); if(cr) s+=crossCost(netOf[i]); return s; };
  clock_t t0=clock(); double T0=20,T1=.02; double fr_=0; long it=0; double T=T0,wo=4;
  for(;;it++){ if((it&255)==0){ fr_=double(clock()-t0)/CLOCKS_PER_SEC/tl; if(fr_>1) break; T=T0*pow(T1/T0,fr_); wo=4+60*fr_*fr_; cr=fr_>.35; }
    int i=fr[g()%fr.size()]; It o=I[i]; auto ob=bx[i]; int mv=g()%10; 
    if(nf&&g()%40==0){ int a=g()%nf,b=g()%nf; if(a==b) continue; int pa=FX[a].first,pb=FX[b].first,na=I[fi].p[pa].net,nb=I[fi].p[pb].net; auto has=[](vector<int>&v,int z){return find(v.begin(),v.end(),z)!=v.end();}; if(na==nb||!has(FX[a].second,nb)||!has(FX[b].second,na)) continue;
      double A=(na>=0?netCost(na):0)+(nb>=0?netCost(nb):0); if(cr) A+=crossCost({na,nb}); auto sw=[&](int p,int from,int to){ if(from>=0){auto&v=net[from]; v.erase(find(v.begin(),v.end(),make_pair(fi,p)));} if(to>=0) net[to].push_back({fi,p}); I[fi].p[p].net=to; }; sw(pa,na,nb); sw(pb,nb,na); double Bc=(na>=0?netCost(na):0)+(nb>=0?netCost(nb):0); if(cr) Bc+=crossCost({na,nb}); if(Bc>A&&U(0,1)>exp((A-Bc)/T)){ sw(pa,nb,na); sw(pb,na,nb); } continue; }
    if(mv==0){ int j=fr[g()%fr.size()]; if(j==i) continue; It p=I[j]; auto pb=bx[j]; double a=local(i,wo)+local(j,wo); swap(I[i].x,I[j].x); swap(I[i].y,I[j].y); box(I[i],bx[i].data()); box(I[j],bx[j].data()); double b=local(i,wo)+local(j,wo); if(b>a&&U(0,1)>exp((a-b)/T)){I[i]=o;I[j]=p;bx[i]=ob;bx[j]=pb;} continue; }
    double a=local(i,wo); if(mv<3) I[i].r=(I[i].r+1+g()%3)%4; double R=.15+14*pow(1-fr_,2.2); if(mv>=2){ I[i].x=round((I[i].x+U(-R,R))*20)/20; I[i].y=round((I[i].y+U(-R,R))*20)/20; } box(I[i],bx[i].data()); double b=local(i,wo); if(b>a&&U(0,1)>exp((a-b)/T)){I[i]=o;bx[i]=ob;} }
  double ovl=0,wl=0; for(int i=0;i<N;i++) if(I[i].fr) ovl+=partCost(i); for(int n=0;n<NN;n++) wl+=netCost(n); double pr=0; for(int k=0;k<np;k++) pr+=prCost(k);
  vector<int> al; for(int n=0;n<NN;n++) al.push_back(n); double xc=crossCost(al)/CX; pr+=xc*CX; FILE*h=fopen(v[2],"w"); fprintf(h,"%f %f %f %f\n",ovl,wl,pr,xc); for(int i:fr) fprintf(h,"%d %.3f %.3f %d\n",i,I[i].x,I[i].y,I[i].r*90); for(auto&q:FX) fprintf(h,"P %d %d\n",q.first,I[fi].p[q.first].net); fclose(h); }
