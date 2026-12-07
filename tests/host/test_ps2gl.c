#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <GL/gl.h>
#include "ps2gl/context.h"
struct ps2gl_impl_texture_t { int w,h; void *mem; PS2GL_TexturePSM psm; u32 pal[256]; int ncolors; int rt; int wrap; };
static int ntri, nline, ntex; static PS2GL_Vertex last[3]; static GLboolean blend;
static GLsizei W(PS2GL_Renderer*r){return 640;} static GLsizei H(PS2GL_Renderer*r){return 448;}
static void nop(){}
static GLboolean atest; static GLenum afunc; static GLclampf aref;
static void SetAlphaTest(PS2GL_Renderer*r,GLboolean e,GLenum f,GLclampf v){atest=e;afunc=f;aref=v;}
static GLenum beq;
static void SetBlend(PS2GL_Renderer*r,GLboolean e,GLenum s,GLenum d,GLenum q){blend=e;beq=q;}
static void Line(PS2GL_Renderer*r,GLenum m,PS2GL_Vertex*a,PS2GL_Vertex*b){nline++;}
static void Tri(PS2GL_Renderer*r,GLenum m,PS2GL_Vertex*a,PS2GL_Vertex*b,PS2GL_Vertex*c){ntri++;last[0]=*a;last[1]=*b;last[2]=*c;}
static void TTri(PS2GL_Renderer*r,GLenum m,PS2GL_Vertex*a,PS2GL_Vertex*b,PS2GL_Vertex*c,PS2GL_ImplTexture*t){ntex++;}
static PS2GL_ImplTexture*CT(int w,int h,PS2GL_TexturePSM p,PS2GL_TextureFilter f){PS2GL_ImplTexture*t=calloc(1,sizeof*t);t->w=w;t->h=h;t->psm=p;return t;}
static void SP(PS2GL_ImplTexture*t,const u32*c,int n){for(int i=0;i<n;i++)t->pal[i]=c[i];t->ncolors=n;}
static void*AM(PS2GL_ImplTexture*t){return t->mem=malloc(t->w*t->h*4);}
static u32 GS(PS2GL_ImplTexture*t){return t->w*t->h*4;}
static void FT(PS2GL_Renderer*r,PS2GL_ImplTexture*t){}
static void SF(PS2GL_ImplTexture*t,PS2GL_TextureFilter f){}
static void SW(PS2GL_ImplTexture*t,GLboolean s,GLboolean tt){t->wrap=(s?1:0)|(tt?2:0);}
static int ndestroy, ninval;
static void*GM(PS2GL_ImplTexture*t){return t->mem;}
static void IV(PS2GL_Renderer*r,PS2GL_ImplTexture*t){ninval++;}
static void DT(PS2GL_Renderer*r,PS2GL_ImplTexture*t){ndestroy++;free(t->mem);free(t);}
static int nsprite; static PS2GL_Vertex sa, sb; static PS2GL_ImplTexture *stex;
static void Spr(PS2GL_Renderer*r,PS2GL_Vertex*a,PS2GL_Vertex*b,PS2GL_ImplTexture*t){nsprite++;sa=*a;sb=*b;stex=t;}
static PS2GL_ImplTexture *rtarget; static int nsettarget;
static GLboolean MRT(PS2GL_Renderer*r,PS2GL_ImplTexture*t){if(t->psm!=PS2GL_PSM_32)return GL_FALSE;t->rt=1;free(t->mem);t->mem=NULL;return GL_TRUE;}
static void SRT(PS2GL_Renderer*r,PS2GL_ImplTexture*t){rtarget=t;nsettarget++;}
static GLboolean MST(PS2GL_Renderer*r,PS2GL_ImplTexture*t,int*w,int*h){free(t->mem);t->mem=NULL;t->w=*w=640;t->h=*h=448;t->rt=2;return GL_TRUE;}
static int nlut, lsx, ldx, lw; static u32 lred[256];
static GLboolean DCL(PS2GL_Renderer*r,PS2GL_ImplTexture*t,const u32*const l[3],int sx,int sy,int w,int h,int dx,int dy){nlut++;lsx=sx;ldx=dx;lw=w;memcpy(lred,l[0],sizeof lred);return GL_TRUE;}
static int rpy; static GLboolean RP(PS2GL_Renderer*r,int x,int y,int w,int h,GLubyte*o){rpy=y;for(int j=0;j<h;j++)for(int i=0;i<w*4;i++)o[j*w*4+i]=(GLubyte)(j*16+i);return GL_TRUE;}
static GLboolean RTP(PS2GL_Renderer*r,PS2GL_ImplTexture*t,GLubyte*o){for(int i=0;i<t->w*t->h*4;i++)o[i]=(GLubyte)(i+7);return GL_TRUE;}
static int ndt, ndtv, dtmax; static GLenum dtmode; static float dtcull; static GLboolean dtret=GL_TRUE; static PS2GL_TransformParams dtparams;
static GLboolean DTr(PS2GL_Renderer*r,GLenum m,const PS2GL_Vertex*v,int n,const PS2GL_TransformParams*p){ndt++;ndtv+=n;if(n>dtmax)dtmax=n;dtmode=m;dtcull=p->Cull;dtparams=*p;return dtret;}
static int ndc, ndcv; static PS2GL_CompactVertices dcv; static GLboolean dcret=GL_TRUE;
static GLboolean DCo(PS2GL_Renderer*r,const PS2GL_CompactVertices*v,const PS2GL_TransformParams*p){ndc++;ndcv+=v->Count;dcv=*v;return dcret;}
#define CHECK(c) do{ if(!(c)){printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#c); fails++;} }while(0)
int main(){ int fails=0;
 PS2GL_Renderer r={0}; r.GetWidth=W;r.GetHeight=H;r.ClearColor=(void*)nop;r.SwapBuffers=(void*)nop;r.SetScissor=(void*)nop;r.ResetScissor=(void*)nop;r.SetDepthMask=(void*)nop;r.SetDepthFunc=(void*)nop;r.EnableDepthTest=(void*)nop;r.SetBlend=SetBlend;r.SetAlphaTest=SetAlphaTest;r.DrawLine=Line;r.DrawFilledTriangle=Tri;r.DrawFilledTexturedTriangle=TTri;r.CreateImplTexture=CT;r.AllocateImplTextureMem=AM;r.GetImplTextureSize=GS;r.FinishImplTextureCreation=FT;r.SetImplTextureFilter=SF;r.GetImplTextureMem=GM;r.InvalidateImplTexture=IV;r.DestroyImplTexture=DT;r.SetImplTexturePalette=SP;
 PS2GL_Init(&r);
 glViewport(0,0,640,448);
 glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,640,448,0,-1,1);
 glMatrixMode(GL_MODELVIEW); glLoadIdentity();
 glClearColor(1,0,0,1);
 CHECK(gl.Draw.Current.Color[0]==1.f && gl.Draw.Current.Color[1]==1.f); /* clear color no longer leaks */
 CHECK(!strcmp((const char*)glGetString(GL_VERSION),"1.1"));
 CHECK(strstr((const char*)glGetString(GL_EXTENSIONS),"GL_EXT_framebuffer_object")!=NULL);
 /* raylib-like DrawRectangle(10,20,100,50) as CCW quad */
 glEnable(GL_BLEND);
 glBegin(GL_QUADS); glColor4ub(255,0,0,255);
 glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush();
 CHECK(ntri==2); CHECK(blend);
 CHECK(fabsf(last[0].Coords[0]-10)<1e-3 && fabsf(last[0].Coords[1]-20)<1e-3);
 CHECK(fabsf(last[1].Coords[0]-110)<1e-3 && fabsf(last[1].Coords[1]-70)<1e-3);
 CHECK(fabsf(last[0].Color[0]-1.f)<1e-6 && last[0].Color[1]==0.f);
 /* culling: raylib quads are CCW in GL; enabling back face culling must keep them */
 glEnable(GL_CULL_FACE); ntri=0;
 glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush();
 CHECK(ntri==2);
 glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(110,20); glVertex2f(110,70); glVertex2f(10,70); glEnd(); glFlush();
 CHECK(ntri==2); /* CW quad culled */
 glDisable(GL_CULL_FACE);
 /* lines */
 glBegin(GL_LINES); glVertex2f(0,0); glVertex2f(5,5); glVertex2f(1,1); glVertex2f(2,2); glEnd(); glFlush(); CHECK(nline==2);
 /* textures: parameters before image must not crash, RGBA alpha converted
    (RGBA32 storage, palettes are tested below) */
 PS2GL_SetAutoPalette(GL_FALSE);
 GLuint t; glGenTextures(1,&t); CHECK(t==1); glBindTexture(GL_TEXTURE_2D,t);
 glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
 unsigned char px[8]={1,2,3,255, 4,5,6,0};
 glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,1,0,GL_RGBA,GL_UNSIGNED_BYTE,px);
 CHECK(glGetError()==GL_NO_ERROR);
 unsigned char *m=gl.Tex.Textures[t].ImplTexture->mem; CHECK(m[3]==0x80 && m[7]==0 && m[4]==4);
 glEnable(GL_TEXTURE_2D);
 glBegin(GL_TRIANGLES); glVertex2f(0,0);glVertex2f(0,10);glVertex2f(10,10); glEnd(); glFlush(); CHECK(ntex==1);
 /* glTexSubImage2D updates the RAM copy (RGB row of 1 pixel at x=1) */
 unsigned char sub[3]={9,8,7}; ninval=0;
 glTexSubImage2D(GL_TEXTURE_2D,0,1,0,1,1,GL_RGB,GL_UNSIGNED_BYTE,sub);
 CHECK(glGetError()==GL_NO_ERROR); CHECK(m[4]==9 && m[5]==8 && m[6]==7 && m[7]==0x80 && m[0]==1); CHECK(ninval==1);
 glTexSubImage2D(GL_TEXTURE_2D,0,1,0,2,1,GL_RGB,GL_UNSIGNED_BYTE,sub); CHECK(glGetError()==GL_INVALID_VALUE);
 PS2GL_SetAutoPalette(GL_TRUE);
 /* re-specifying and deleting release the renderer texture */
 ndestroy=0; glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,1,0,GL_RGBA,GL_UNSIGNED_BYTE,px); CHECK(ndestroy==1);
 glDeleteTextures(1,&t); CHECK(!gl.Tex.Textures[t].Used); CHECK(ndestroy==2);
 /* big batch split */
 ntri=0; glDisable(GL_TEXTURE_2D);
 glBegin(GL_TRIANGLES); for(int i=0;i<3*2000;i++) glVertex2f(i%3==1?10:0, i%3==2?10:0); glEnd(); glFlush();
 CHECK(ntri==2000);
 /* perspective: behind camera dropped */
 glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1,1,-1,1,1,100);
 glMatrixMode(GL_MODELVIEW); glLoadIdentity(); ntri=0;
 glBegin(GL_TRIANGLES); glVertex3f(0,0,5); glVertex3f(1,0,5); glVertex3f(0,1,5); glEnd(); glFlush(); CHECK(ntri==0);
 glBegin(GL_TRIANGLES); glVertex3f(-1,-1,-5); glVertex3f(1,-1,-5); glVertex3f(0,1,-5); glEnd(); glFlush(); CHECK(ntri==1);
 CHECK(last[0].Coords[2]>0 && last[0].Coords[2]<1);
 /* near plane clipping: one vertex behind the near plane => quad => 2 triangles */
 ntri=0; glBegin(GL_TRIANGLES); glVertex3f(-1,-1,-5); glVertex3f(1,-1,-5); glVertex3f(0,0,5); glEnd(); glFlush(); CHECK(ntri==2);
 for(int k=0;k<3;k++) CHECK(last[k].Coords[2]>=-1e-4 && last[k].Coords[2]<=1+1e-4);
 /* two vertices behind => 1 triangle */
 ntri=0; glBegin(GL_TRIANGLES); glVertex3f(-1,-1,-5); glVertex3f(1,-1,5); glVertex3f(0,1,5); glEnd(); glFlush(); CHECK(ntri==1);
 /* huge triangle is kept inside the guard band */
 ntri=0; glBegin(GL_TRIANGLES); glVertex3f(-1000,-1000,-2); glVertex3f(1000,-1000,-2); glVertex3f(0,1000,-2); glEnd(); glFlush(); CHECK(ntri>=1);
 for(int k=0;k<3;k++) CHECK(fabsf(last[k].Coords[0])<2048 && fabsf(last[k].Coords[1])<2048);
 /* lines crossing the near plane are clipped, not dropped */
 nline=0; glBegin(GL_LINES); glVertex3f(0,0,-5); glVertex3f(0,0,5); glEnd(); glFlush(); CHECK(nline==1);
 nline=0; glBegin(GL_LINES); glVertex3f(0,0,5); glVertex3f(1,0,5); glEnd(); glFlush(); CHECK(nline==0);
 /* farther than the far plane */
 ntri=0; glBegin(GL_TRIANGLES); glVertex3f(-1,-1,-500); glVertex3f(1,-1,-500); glVertex3f(0,1,-500); glEnd(); glFlush(); CHECK(ntri==0);
 /* alpha test */
 CHECK(!glIsEnabled(GL_ALPHA_TEST)); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER,0.5f); CHECK(glIsEnabled(GL_ALPHA_TEST));
 glBegin(GL_TRIANGLES); glVertex3f(-1,-1,-5); glVertex3f(1,-1,-5); glVertex3f(0,1,-5); glEnd(); glFlush();
 CHECK(atest && afunc==GL_GREATER && fabsf(aref-0.5f)<1e-6);
 glAlphaFunc(0x1234,0.f); CHECK(glGetError()==GL_INVALID_ENUM); glDisable(GL_ALPHA_TEST);
 /* sprites: axis aligned quads become one sprite when the renderer has DrawSprite */
 r.DrawSprite=Spr;
 glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,640,448,0,-1,1);
 glMatrixMode(GL_MODELVIEW); glLoadIdentity();
 ntri=nsprite=0; glBegin(GL_QUADS); glColor4ub(0,255,0,255);
 glVertex2f(110,70); glVertex2f(110,20); glVertex2f(10,20); glVertex2f(10,70); glEnd(); glFlush();
 CHECK(nsprite==1 && ntri==0 && stex==NULL);
 CHECK(sa.Coords[0]==10 && sa.Coords[1]==20 && sb.Coords[0]==110 && sb.Coords[1]==70);
 CHECK(sb.Color[1]==1.f && sb.Color[0]==0.f);
 /* textured, flipped horizontally: u goes from 1 at the left to 0 at the right */
 { GLuint t; GLubyte px[16]={0}; glGenTextures(1,&t); glBindTexture(GL_TEXTURE_2D,t);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,px); glEnable(GL_TEXTURE_2D);
   nsprite=ntex=0; glBegin(GL_QUADS);
   glTexCoord2f(1,0); glVertex2f(10,20); glTexCoord2f(1,1); glVertex2f(10,70);
   glTexCoord2f(0,1); glVertex2f(110,70); glTexCoord2f(0,0); glVertex2f(110,20); glEnd(); glFlush();
   CHECK(nsprite==1 && ntex==0 && stex!=NULL);
   CHECK(sa.TexCoords[0]==1 && sa.TexCoords[1]==0 && sb.TexCoords[0]==0 && sb.TexCoords[1]==1);
   /* rotated texture mapping can't be a sprite */
   nsprite=ntex=0; glBegin(GL_QUADS);
   glTexCoord2f(0,0); glVertex2f(10,20); glTexCoord2f(1,0); glVertex2f(10,70);
   glTexCoord2f(1,1); glVertex2f(110,70); glTexCoord2f(0,1); glVertex2f(110,20); glEnd(); glFlush();
   CHECK(nsprite==0 && ntex==2);
   glDisable(GL_TEXTURE_2D); glDeleteTextures(1,&t); }
 /* rotated quad, different vertex colors and culled quads */
 nsprite=ntri=0; glBegin(GL_QUADS); glVertex2f(60,10); glVertex2f(10,60); glVertex2f(60,110); glVertex2f(110,60); glEnd(); glFlush();
 CHECK(nsprite==0 && ntri==2);
 nsprite=ntri=0; glBegin(GL_QUADS); glColor4ub(255,0,0,255); glVertex2f(10,20); glVertex2f(10,70);
 glColor4ub(0,0,255,255); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush();
 CHECK(nsprite==0 && ntri==2);
 glEnable(GL_CULL_FACE); glCullFace(GL_BACK);
 nsprite=ntri=0; glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(110,20); glVertex2f(110,70); glVertex2f(10,70); glEnd(); glFlush();
 CHECK(nsprite==0 && ntri==0);
 glDisable(GL_CULL_FACE);
 /* matrices changed between batches are picked up */
 glTranslatef(5,0,0);
 nsprite=0; glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush();
 CHECK(nsprite==1 && sa.Coords[0]==15);
 glLoadIdentity();
 /* viewport changed between batches is picked up (cached window mapping) */
 glViewport(0,0,320,224);
 nsprite=0; glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush();
 CHECK(nsprite==1 && sa.Coords[0]==5 && sb.Coords[0]==55);
 glViewport(0,0,640,448);
 /* blending changed between batches is picked up (cached render state) */
 glDisable(GL_BLEND); glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush(); CHECK(!blend);
 glEnable(GL_BLEND); glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush(); CHECK(blend);
 /* GL_QUADS in a row are drawn together: raylib text switches texturing
    off and on around every glyph, the pending quads keep their texture */
 { GLuint t[2]; GLubyte px[16]={0}; glGenTextures(2,t);
   for(int k=0;k<2;k++){ glBindTexture(GL_TEXTURE_2D,t[k]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,px); }
   PS2GL_ImplTexture *i0=gl.Tex.Textures[t[0]].ImplTexture, *i1=gl.Tex.Textures[t[1]].ImplTexture;
   nsprite=0;
   for(int k=0;k<3;k++){ glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D,t[0]);
     glBegin(GL_QUADS); glTexCoord2f(0,0); glVertex2f(10+20*k,20); glTexCoord2f(0,1); glVertex2f(10+20*k,30);
     glTexCoord2f(1,1); glVertex2f(20+20*k,30); glTexCoord2f(1,0); glVertex2f(20+20*k,20); glEnd();
     glDisable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D,0); }
   CHECK(nsprite==0 && gl.Draw.PendingQuads && gl.Draw.VertexCount==12); /* still pending */
   glFlush(); CHECK(nsprite==3 && stex==i0 && sa.Coords[0]==50 && !gl.Draw.PendingQuads);
   /* another texture: the pending quads are drawn first, with their texture */
   glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D,t[0]); nsprite=0;
   glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,30); glVertex2f(20,30); glVertex2f(20,20); glEnd();
   glBindTexture(GL_TEXTURE_2D,t[1]);
   glBegin(GL_QUADS); glVertex2f(30,20); glVertex2f(30,30); glVertex2f(40,30); glVertex2f(40,20); glEnd();
   CHECK(nsprite==1 && stex==i0 && sa.Coords[0]==10);
   /* a state change draws them with the state they were given with */
   glTranslatef(100,0,0); CHECK(nsprite==2 && stex==i1 && sa.Coords[0]==30);
   glLoadIdentity();
   /* an incomplete quad is dropped without shifting the next ones */
   nsprite=0; glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,30); glVertex2f(20,30); glVertex2f(20,20); glVertex2f(0,0); glEnd();
   glBegin(GL_QUADS); glVertex2f(30,20); glVertex2f(30,30); glVertex2f(40,30); glVertex2f(40,20); glEnd();
   glFlush(); CHECK(nsprite==2 && sa.Coords[0]==30);
   /* more quads than the vertex buffer holds */
   nsprite=0; glBegin(GL_QUADS);
   for(int k=0;k<1500;k++){ glVertex2f(10,20); glVertex2f(10,30); glVertex2f(20,30); glVertex2f(20,20); }
   glEnd(); glFlush(); CHECK(nsprite==1500);
   /* the frame end draws them */
   nsprite=0; glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,30); glVertex2f(20,30); glVertex2f(20,20); glEnd();
   CHECK(nsprite==0); r.SwapBuffers(&r); CHECK(nsprite==1 && !gl.Draw.PendingQuads);
   glDisable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D,0); glDeleteTextures(2,t); }
 /* automatic palettes: <= 16 colors => T4, <= 256 => T8, more => RGBA32 */
 { GLuint t; glGenTextures(1,&t); glBindTexture(GL_TEXTURE_2D,t);
   static GLubyte img[64*64*4];
   for(int i=0;i<64*64;i++){ img[i*4]=(i%3)*100; img[i*4+1]=0; img[i*4+2]=255; img[i*4+3]=(i%2)?255:0; }
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,img);
   PS2GL_ImplTexture *it=gl.Tex.Textures[t].ImplTexture;
   CHECK(it->psm==PS2GL_PSM_T4 && it->ncolors==6 && gl.Tex.Textures[t].PaletteBits==4);
   /* texel 1: color 100,0,255 alpha 0x80 */
   { u8 *m=it->mem; int idx=(m[0]>>4)&0xF; u8 *c=(u8*)&it->pal[idx]; CHECK(c[0]==100 && c[2]==255 && c[3]==0x80); }
   for(int i=0;i<64*64;i++) img[i*4]=i%200;
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,img);
   it=gl.Tex.Textures[t].ImplTexture; CHECK(it->psm==PS2GL_PSM_T8 && it->ncolors==200);
   for(int i=0;i<64*64;i++) img[i*4+1]=i%255;
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,img);
   it=gl.Tex.Textures[t].ImplTexture; CHECK(it->psm==PS2GL_PSM_32 && gl.Tex.Textures[t].Palette==NULL);
   /* sub image on a paletted texture turns it into RGBA32 with the same texels */
   for(int i=0;i<64*64;i++){ img[i*4]=0; img[i*4+1]=0; img[i*4+2]=(i&1)?255:0; img[i*4+3]=255; }
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,img);
   CHECK(gl.Tex.Textures[t].ImplTexture->psm==PS2GL_PSM_T4);
   GLubyte red[4]={255,0,0,255}; glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,red);
   it=gl.Tex.Textures[t].ImplTexture; CHECK(it->psm==PS2GL_PSM_32 && gl.Tex.Textures[t].PaletteBits==0);
   { u8 *m=it->mem; CHECK(m[0]==255 && m[2]==0 && m[4+2]==255 && m[4+3]==0x80 && m[8+2]==0); }
   /* disabled */
   PS2GL_SetAutoPalette(GL_FALSE);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,img);
   CHECK(gl.Tex.Textures[t].ImplTexture->psm==PS2GL_PSM_32);
   PS2GL_SetAutoPalette(GL_TRUE);
   glDeleteTextures(1,&t); }
 { /* render to texture (EXT framebuffer objects) */
   r.MakeRenderTarget=MRT; r.SetRenderTarget=SRT;
   glViewport(0,0,640,448); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,640,448,0,-1,1); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
   GLuint tex; glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,320,240,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
   CHECK(gl.Tex.Textures[tex].PaletteBits==4); /* an empty image has one color */
   GLuint fb; glGenFramebuffersEXT(1,&fb); CHECK(fb==1); glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,fb);
   CHECK(glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT)==GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT_EXT);
   CHECK(rtarget==NULL && !gl.Fb.DrawingToTexture);
   GLuint rb; glGenRenderbuffersEXT(1,&rb); glBindRenderbufferEXT(GL_RENDERBUFFER_EXT,rb);
   glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT,GL_DEPTH_COMPONENT24,320,240);
   glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT,GL_DEPTH_ATTACHMENT_EXT,GL_RENDERBUFFER_EXT,rb);
   glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT,GL_COLOR_ATTACHMENT0_EXT,GL_TEXTURE_2D,tex,0);
   PS2GL_ImplTexture *rt=gl.Tex.Textures[tex].ImplTexture;
   CHECK(glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT)==GL_FRAMEBUFFER_COMPLETE_EXT);
   CHECK(rt->psm==PS2GL_PSM_32 && rt->rt && rtarget==rt && gl.Fb.DrawingToTexture);
   CHECK(gl.Tex.Textures[tex].IsRenderTarget && gl.Fb.Framebuffers[fb].DepthRenderbuffer==rb);
   { GLint v=0; glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT,&v); CHECK(v==(GLint)fb);
     glGetFramebufferAttachmentParameterivEXT(GL_FRAMEBUFFER_EXT,GL_DEPTH_ATTACHMENT_EXT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE_EXT,&v); CHECK(v==GL_RENDERBUFFER_EXT);
     glGetFramebufferAttachmentParameterivEXT(GL_FRAMEBUFFER_EXT,GL_DEPTH_ATTACHMENT_EXT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME_EXT,&v); CHECK(v==(GLint)rb);
     glGetFramebufferAttachmentParameterivEXT(GL_FRAMEBUFFER_EXT,GL_COLOR_ATTACHMENT0_EXT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE_EXT,&v); CHECK(v==GL_TEXTURE); }
   /* raylib BeginTextureMode: viewport and top-left ortho of the texture size */
   glViewport(0,0,320,240); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,320,240,0,-1,1); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
   glDisable(GL_TEXTURE_2D); nsprite=0;
   glBegin(GL_QUADS); glVertex2f(10,0); glVertex2f(10,20); glVertex2f(50,20); glVertex2f(50,0); glEnd(); glFlush();
   /* like OpenGL, the top of the image is at the end of the texture */
   CHECK(nsprite==1 && fabsf(sa.Coords[0]-10)<1e-3 && fabsf(sa.Coords[1]-220)<1e-3 && fabsf(sb.Coords[1]-240)<1e-3);
   /* counter clockwise triangles stay front facing */
   glEnable(GL_CULL_FACE); ntri=0;
   glBegin(GL_TRIANGLES); glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glEnd(); glFlush(); CHECK(ntri==1);
   glBegin(GL_TRIANGLES); glVertex2f(10,20); glVertex2f(110,70); glVertex2f(10,70); glEnd(); glFlush(); CHECK(ntri==1);
   glDisable(GL_CULL_FACE);
   /* the image only exists in VRAM */
   GLubyte px1[4]={1,2,3,4}; glGetError();
   glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px1); CHECK(glGetError()==GL_INVALID_OPERATION);
   glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,0); CHECK(rtarget==NULL && !gl.Fb.DrawingToTexture);
   CHECK(glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT)==GL_FRAMEBUFFER_COMPLETE_EXT);
   /* a new image keeps the texture a render target */
   glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,fb); CHECK(rtarget==rt);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,64,32,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
   rt=gl.Tex.Textures[tex].ImplTexture; CHECK(rt->rt && rt->psm==PS2GL_PSM_32 && rtarget==rt);
   /* deleting the texture detaches it */
   glDeleteTextures(1,&tex); CHECK(rtarget==NULL && gl.Fb.Framebuffers[fb].ColorTexture==0 && !gl.Fb.DrawingToTexture);
   CHECK(glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT)==GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT_EXT);
   glDeleteFramebuffersEXT(1,&fb); CHECK(gl.Fb.BoundFramebuffer==0 && !glIsFramebufferEXT(fb));
   glDeleteRenderbuffersEXT(1,&rb);
   /* without renderer support the framebuffer is unsupported */
   r.MakeRenderTarget=NULL; r.SetRenderTarget=NULL;
   glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,8,8,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
   glGenFramebuffersEXT(1,&fb); glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,fb); glGetError();
   glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT,GL_COLOR_ATTACHMENT0_EXT,GL_TEXTURE_2D,tex,0);
   CHECK(glGetError()==GL_OUT_OF_MEMORY);
   CHECK(glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT)!=GL_FRAMEBUFFER_COMPLETE_EXT);
   glBindFramebufferEXT(GL_FRAMEBUFFER_EXT,0); glDeleteFramebuffersEXT(1,&fb); glDeleteTextures(1,&tex);
   glViewport(0,0,640,448);
 }
 { /* GL_PS2_draw_bounds and GL_PS2_screen_texture */
   glViewport(0,0,640,448); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,640,448,0,-1,1); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
   GLint rc[4]={1,1,1,1};
   void *spr=r.DrawSprite, *tri=r.DrawFilledTriangle;
   glBeginBoundsPS2(); CHECK(r.DrawSprite!=spr && r.DrawFilledTriangle!=tri);
   CHECK(!glEndBoundsPS2(rc) && rc[2]==0); /* nothing drawn */
   CHECK((void*)r.DrawSprite==spr && (void*)r.DrawFilledTriangle==tri);
   int n0=nsprite, t0=ntri;
   glBeginBoundsPS2();
   glBegin(GL_QUADS); glVertex2f(100,50); glVertex2f(100,80); glVertex2f(300,80); glVertex2f(300,50); glEnd(); glFlush();
   glBegin(GL_TRIANGLES); glVertex2f(10.5f,200); glVertex2f(50,400); glVertex2f(20,300); glEnd(); glFlush();
   CHECK(glEndBoundsPS2(rc)); CHECK(nsprite==n0+1 && ntri==t0+1); /* still drawn */
   CHECK(rc[0]==10 && rc[1]==50 && rc[2]>=290 && rc[2]<=291 && rc[3]>=350 && rc[3]<=351); /* float rounding */
   glBeginBoundsPS2(); /* edges within 1/32 pixel snap to the whole pixel */
   glBegin(GL_QUADS); glVertex2f(99.98f,50.02f); glVertex2f(99.98f,80.01f); glVertex2f(260.02f,80.01f); glVertex2f(260.02f,50.02f); glEnd(); glFlush();
   CHECK(glEndBoundsPS2(rc) && rc[0]==100 && rc[1]==50 && rc[2]==160 && rc[3]==30);
   glBeginBoundsPS2(); /* clamped to the buffer */
   glBegin(GL_QUADS); glVertex2f(-20,-20); glVertex2f(-20,900); glVertex2f(900,900); glVertex2f(900,-20); glEnd(); glFlush();
   CHECK(glEndBoundsPS2(rc) && rc[0]==0 && rc[1]==0 && rc[2]==640 && rc[3]==448);
   glGetError(); CHECK(!glEndBoundsPS2(rc) && glGetError()==GL_INVALID_OPERATION);
   CHECK(strstr((const char*)glGetString(GL_EXTENSIONS),"GL_PS2_draw_bounds")!=NULL);
   /* screen texture */
   GLuint tex; glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
   glGetError(); glTexImageScreenPS2(GL_TEXTURE_2D); CHECK(glGetError()==GL_INVALID_OPERATION); /* no renderer support */
   r.MakeScreenTexture=MST; glTexImageScreenPS2(GL_TEXTURE_2D); CHECK(glGetError()==GL_NO_ERROR);
   PS2GL_Texture *st=&gl.Tex.Textures[tex];
   CHECK(st->IsScreenTexture && st->Width==640 && st->Height==448 && st->PaletteBits==0 && st->ImplTexture->rt==2);
   GLubyte px[4]={0}; glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px); CHECK(glGetError()==GL_INVALID_OPERATION);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL); CHECK(!st->IsScreenTexture);
   glDeleteTextures(1,&tex); r.MakeScreenTexture=NULL;
   /* wrap: set before and after the image, no hook = no crash */
   glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); CHECK(glGetError()==GL_NO_ERROR);
   r.SetImplTextureWrap=SW;
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
   PS2GL_Texture *wt=&gl.Tex.Textures[tex]; CHECK(wt->ImplTexture->wrap==1);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP); CHECK(wt->ImplTexture->wrap==3);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); CHECK(wt->ImplTexture->wrap==2);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,0x1234); CHECK(glGetError()==GL_INVALID_ENUM && wt->ImplTexture->wrap==2);
   glDeleteTextures(1,&tex); r.SetImplTextureWrap=NULL;
   /* channel LUT */
   GLubyte lut[256*4]; for(int i=0;i<256;i++){lut[i*4]=255-i;lut[i*4+1]=0;lut[i*4+2]=0;lut[i*4+3]=255;}
   glGetError(); glChannelLutPS2(GL_ALPHA,lut); CHECK(glGetError()==GL_INVALID_ENUM);
   glChannelLutPS2(GL_RED,NULL); CHECK(glGetError()==GL_INVALID_VALUE);
   glChannelLutPS2(GL_RED,lut); CHECK(glGetError()==GL_NO_ERROR);
   glGenTextures(1,&tex); glBindTexture(GL_TEXTURE_2D,tex);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,4,4,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
   glDrawChannelLutPS2(0,0,4,4,0,0); CHECK(glGetError()==GL_INVALID_OPERATION); /* not a target */
   r.MakeScreenTexture=MST; glTexImageScreenPS2(GL_TEXTURE_2D);
   glDrawChannelLutPS2(0,0,4,4,0,0); CHECK(glGetError()==GL_INVALID_OPERATION); /* no renderer support */
   r.DrawChannelLut=DCL;
   glDrawChannelLutPS2(0,0,-1,4,0,0); CHECK(glGetError()==GL_INVALID_VALUE && nlut==0);
   glDrawChannelLutPS2(0,0,0,4,0,0); CHECK(glGetError()==GL_NO_ERROR && nlut==0);
   glDrawChannelLutPS2(8,0,32,16,100,0); CHECK(glGetError()==GL_NO_ERROR && nlut==1 && lsx==8 && ldx==100 && lw==32);
   CHECK(lred[0]==(255u|0x80u<<24) && lred[255]==(0x80u<<24)); /* alpha 255 -> 0x80 */
   glDeleteTextures(1,&tex); r.MakeScreenTexture=NULL; r.DrawChannelLut=NULL;
   CHECK(strstr((const char*)glGetString(GL_EXTENSIONS),"GL_PS2_channel_lut")!=NULL);
 }
 /* blend equation */
 { glEnable(GL_BLEND); glBlendEquation(GL_FUNC_SUBTRACT); CHECK(glGetError()==GL_NO_ERROR);
   glBegin(GL_TRIANGLES); glVertex2f(0,0); glVertex2f(1,0); glVertex2f(0,1); glEnd(); glFlush();
   CHECK(blend && beq==GL_FUNC_SUBTRACT);
   glBlendEquation(GL_MAX); CHECK(glGetError()==GL_INVALID_OPERATION);
   glBlendEquation(0x1234); CHECK(glGetError()==GL_INVALID_ENUM);
   glBlendEquation(GL_FUNC_ADD); glDisable(GL_BLEND); }
 /* a white texture (raylib's shapes texture) is drawn untextured */
 { GLuint wt; GLubyte white[8]={255,255,255,255,255,255,255,255}, grey[4]={255,255,255,254};
   glGenTextures(1,&wt); glBindTexture(GL_TEXTURE_2D,wt); glEnable(GL_TEXTURE_2D);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,1,0,GL_RGBA,GL_UNSIGNED_BYTE,white);
   CHECK(gl.Tex.Textures[wt].IsWhite);
   int t0=ntri, x0=ntex; glBegin(GL_TRIANGLES); glTexCoord2f(0,0); glVertex2f(0,0); glVertex2f(1,0); glVertex2f(0,1); glEnd(); glFlush();
   CHECK(ntri==t0+1 && ntex==x0);
   glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,grey); CHECK(!gl.Tex.Textures[wt].IsWhite);
   glBegin(GL_TRIANGLES); glVertex2f(0,0); glVertex2f(1,0); glVertex2f(0,1); glEnd(); glFlush(); CHECK(ntex==x0+1);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,grey); CHECK(!gl.Tex.Textures[wt].IsWhite);
   glDisable(GL_TEXTURE_2D); glDeleteTextures(1,&wt); }
 /* glReadPixels */
 { GLubyte px[2*3*4]; memset(px,0xAA,sizeof px);
   glReadPixels(0,0,2,3,GL_RGBA,GL_UNSIGNED_BYTE,px); CHECK(glGetError()==GL_INVALID_OPERATION && px[0]==0); /* no renderer support */
   r.ReadPixels=RP;
   glReadPixels(10,5,2,3,GL_RGBA,GL_UNSIGNED_BYTE,px); CHECK(glGetError()==GL_NO_ERROR);
   CHECK(rpy==448-5-3); /* screen: GS rows go down */
   CHECK(px[0]==32 && px[8]==16 && px[16]==0 && px[17]==1); /* bottom row first */
   GLubyte rgb[2*3*3]; glReadPixels(10,5,2,3,GL_RGB,GL_UNSIGNED_BYTE,rgb);
   CHECK(rgb[0]==32 && rgb[3]==36 && rgb[12]==0 && rgb[14]==2);
   glReadPixels(0,0,1,1,GL_LUMINANCE,GL_UNSIGNED_BYTE,px); CHECK(glGetError()==GL_INVALID_ENUM);
   r.ReadPixels=NULL; }
 /* glGetTexImage: RAM textures (32 bits and palettes), render targets */
 { GLuint gt; GLubyte img[4*4]={10,20,30,255, 40,50,60,128, 70,80,90,0, 10,20,30,255}, out[16], rgb[12];
   glGenTextures(1,&gt); glBindTexture(GL_TEXTURE_2D,gt);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,img);
   CHECK(gl.Tex.Textures[gt].PaletteBits==4); /* 3 colors */
   glGetError(); memset(out,0xAA,16); glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,out);
   CHECK(glGetError()==GL_NO_ERROR && !memcmp(out,img,4) && out[4]==40 && out[7]==128 && out[11]==0 && !memcmp(out+12,img+12,4));
   PS2GL_SetAutoPalette(GL_FALSE);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,img); CHECK(gl.Tex.Textures[gt].PaletteBits==0);
   glGetTexImage(GL_TEXTURE_2D,0,GL_RGB,GL_UNSIGNED_BYTE,rgb); CHECK(rgb[0]==10 && rgb[3]==40 && rgb[8]==90 && rgb[11]==30);
   PS2GL_SetAutoPalette(GL_TRUE);
   glGetTexImage(GL_TEXTURE_2D,0,GL_LUMINANCE,GL_UNSIGNED_BYTE,out); CHECK(glGetError()==GL_INVALID_ENUM);
   r.MakeScreenTexture=MST; glTexImageScreenPS2(GL_TEXTURE_2D); glGetError();
   GLubyte *big=malloc(640*448*4); glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,big); CHECK(glGetError()==GL_INVALID_OPERATION); /* no hook */
   r.ReadTexturePixels=RTP; glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,big); CHECK(glGetError()==GL_NO_ERROR && big[0]==7 && big[5]==12);
   free(big); r.ReadTexturePixels=NULL; r.MakeScreenTexture=NULL; glDeleteTextures(1,&gt); }
 /* DrawTransformed (VU1): chunks inside the guard band go to the renderer,
    the ones crossing a plane through the EE path, the ones outside nowhere */
 { r.DrawTransformed=DTr; glDisable(GL_CULL_FACE); glDisable(GL_TEXTURE_2D);
   glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glFrustum(-1,1,-0.7,0.7,1,100);
   glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
   ndt=0; ndtv=0; ntri=0;
   glBegin(GL_TRIANGLES); for(int i=0;i<66;i++) glVertex3f((i%3)*0.1f,(i%2)*0.1f,-5); glEnd(); glFlush();
   CHECK(ndt==2 && ndtv==66 && dtmax==63 && dtmode==GL_TRIANGLES && ntri==0 && dtcull==0.f);
   CHECK(dtparams.ScaleX==320.f && dtparams.OffsetX==320.f && dtparams.ScaleY==-224.f && dtparams.Texture==NULL);
   ndt=0; ndtv=0; dtmax=0;
   glBegin(GL_QUADS); for(int i=0;i<70;i++) glVertex3f((i%4)*0.1f,(i%2)*0.1f,-5); glEnd(); glFlush();
   CHECK(ndt==2 && ndtv==68 && dtmax==64 && dtmode==GL_QUADS && ntri==0); /* the incomplete quad is dropped */
   glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);
   glBegin(GL_TRIANGLES); glVertex3f(0,0,-5); glVertex3f(1,0,-5); glVertex3f(0,1,-5); glEnd();
   CHECK(dtcull==-1.f); /* front faces (CCW) have a negative window area */
   glCullFace(GL_FRONT); glBegin(GL_TRIANGLES); glVertex3f(0,0,-5); glVertex3f(1,0,-5); glVertex3f(0,1,-5); glEnd();
   CHECK(dtcull==1.f);
   glCullFace(GL_BACK); glFrontFace(GL_CW); glBegin(GL_TRIANGLES); glVertex3f(0,0,-5); glVertex3f(1,0,-5); glVertex3f(0,1,-5); glEnd();
   CHECK(dtcull==1.f);
   glFrontFace(GL_CCW); glDisable(GL_CULL_FACE);
   /* crosses the near plane: clipped on the EE */
   ndt=0; ntri=0;
   glBegin(GL_TRIANGLES); glVertex3f(0,0,-5); glVertex3f(1,0,5); glVertex3f(0,1,-5); glEnd();
   CHECK(ndt==0 && ntri>=1);
   /* behind the camera: nothing */
   ntri=0; glBegin(GL_TRIANGLES); glVertex3f(0,0,5); glVertex3f(1,0,5); glVertex3f(0,1,5); glEnd();
   CHECK(ndt==0 && ntri==0);
   /* far outside the guard band on one side: nothing */
   glBegin(GL_TRIANGLES); glVertex3f(100,0,-5); glVertex3f(101,0,-5); glVertex3f(100,1,-5); glEnd();
   CHECK(ndt==0 && ntri==0);
   /* lighting is done on the EE */
   glEnable(GL_LIGHTING); glBegin(GL_TRIANGLES); glVertex3f(0,0,-5); glVertex3f(1,0,-5); glVertex3f(0,1,-5); glEnd();
   CHECK(ndt==0 && ntri==1); glDisable(GL_LIGHTING);
   /* the renderer refuses: EE path */
   ntri=0; dtret=GL_FALSE; glBegin(GL_TRIANGLES); glVertex3f(0,0,-5); glVertex3f(1,0,-5); glVertex3f(0,1,-5); glEnd();
   CHECK(ndt==1 && ntri==1); dtret=GL_TRUE;
   /* 2D quads keep the sprite path */
   glMatrixMode(GL_PROJECTION); glPopMatrix(); glMatrixMode(GL_MODELVIEW); glPopMatrix();
   ndt=0; nsprite=0; glBegin(GL_QUADS); glVertex2f(10,20); glVertex2f(10,70); glVertex2f(110,70); glVertex2f(110,20); glEnd(); glFlush();
   CHECK(ndt==0 && nsprite==1);
   r.DrawTransformed=NULL; }
 /* display lists: geometry kept compact (same normal / texcoords), drawn
    without copying; the rest kept as PS2GL_Vertex */
 { r.DrawTransformed=DTr; r.DrawCompact=DCo; glDisable(GL_CULL_FACE); glDisable(GL_TEXTURE_2D);
   glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glFrustum(-1,1,-0.7,0.7,1,100);
   glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
   GLuint l=glGenLists(2); CHECK(l!=0 && glIsList(l) && glIsList(l+1) && !glIsList(l+2));
   float pos[4*3]={0,0,-5, 1,0,-5, 1,1,-5, 0,1,-5}; GLubyte col[4*4]={255,0,0,255, 0,255,0,255, 0,0,255,255, 10,20,30,40};
   GLushort idx[6]={0,1,2,0,2,3};
   ndt=0; ndc=0; ntri=0;
   glNewList(l,GL_COMPILE);
   glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_COLOR_ARRAY);
   glVertexPointer(3,GL_FLOAT,0,pos); glColorPointer(4,GL_UNSIGNED_BYTE,0,col);
   for(int k=0;k<40;k++) glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,idx); /* 240 vertices */
   glDisableClientState(GL_COLOR_ARRAY); glDisableClientState(GL_VERTEX_ARRAY);
   glEndList(); glFlush();
   CHECK(ndt==0 && ndc==0 && ntri==0 && glGetError()==GL_NO_ERROR); /* GL_COMPILE: nothing drawn */
   glCallList(l);
   CHECK(ndc==3 && ndcv==240 && ndt==0 && ntri==0); /* 96 + 96 + 48 */
   CHECK(dcv.Count==48 && dcv.Positions[3]==1.f && dcv.Positions[5]==-5.f && dcv.Colors[4]==0 && dcv.Colors[5]==255);
   CHECK(dcv.Colors[23]==40 && dcv.Colors[15]==255 && ((size_t)dcv.Positions&15)==0 && ((size_t)dcv.Colors&15)==0);
   /* moved off screen: culled by the batch boxes */
   ndc=0; glPushMatrix(); glTranslatef(100,0,0); glCallList(l); glPopMatrix(); CHECK(ndc==0 && ntri==0);
   /* crossing the near plane: expanded and drawn on the EE */
   ndc=0; glPushMatrix(); glTranslatef(19.5f,0,0); glCallList(l); glPopMatrix(); CHECK(ndc==0 && ntri>0);
   memcpy(last[0].Color,(float[4]){0},16);
   /* the renderer refuses: EE path with the same colors */
   ntri=0; dcret=GL_FALSE; dtret=GL_FALSE; glCallList(l); CHECK(ntri==80 && fabsf(last[0].Color[0]-1.f)<1e-6); dcret=GL_TRUE; dtret=GL_TRUE;
   /* quads with different texcoords: kept as they are, GL_COMPILE_AND_EXECUTE draws them too */
   ndt=0; ndtv=0; ndc=0;
   glNewList(l+1,GL_COMPILE_AND_EXECUTE);
   glBegin(GL_QUADS); for(int i=0;i<8;i++){ glTexCoord2f(i,0); glVertex3f((i%4==1||i%4==2),(i%4>=2),-5);} glEnd();
   glEndList(); glFlush();
   CHECK(ndt==1 && ndtv==8 && dtmode==GL_QUADS);
   ndt=0; ndtv=0; glCallList(l+1); CHECK(ndt==1 && ndtv==8 && dtmode==GL_QUADS && ndc==0);
   /* a list called while another is compiled is recorded in it */
   ndc=0; ndcv=0; glNewList(l+1,GL_COMPILE); glCallList(l); glEndList(); glCallList(l+1); CHECK(ndc==3 && ndcv==240);
   /* arrays recorded compact: without a color array the current color; a normal change starts another batch;
      a texture coordinate array goes through glEnd (recorded as PS2GL_Vertex), in order with the others */
   glEnableClientState(GL_VERTEX_ARRAY); glVertexPointer(3,GL_FLOAT,0,pos);
   ndc=0; ndcv=0; glNewList(l+1,GL_COMPILE); glColor4ub(9,8,7,6); glDrawArrays(GL_TRIANGLES,0,3); glEndList();
   glCallList(l+1); CHECK(ndc==1 && ndcv==3 && dcv.Count==3 && dcv.Colors[0]==9 && dcv.Colors[3]==6 && dcv.Positions[3]==1.f);
   ndc=0; ndcv=0; glNewList(l+1,GL_COMPILE); glNormal3f(0,1,0); glDrawArrays(GL_TRIANGLES,0,3); glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,idx);
   glNormal3f(1,0,0); glDrawArrays(GL_TRIANGLES,1,3); glEndList();
   glCallList(l+1); CHECK(ndc==2 && ndcv==12 && dcv.Count==3 && dcv.Positions[0]==1.f);
   float tc[8]={0}; glTexCoord2f(0,0);
   ndc=0; ndcv=0; glNewList(l+1,GL_COMPILE); glDrawArrays(GL_TRIANGLES,0,3);
   glBegin(GL_TRIANGLES); glVertex3f(0,0,-5); glVertex3f(1,0,-5); glVertex3f(0,1,-5); glEnd();
   glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(2,GL_FLOAT,0,tc); glDrawArrays(GL_TRIANGLES,0,3);
   glDisableClientState(GL_TEXTURE_COORD_ARRAY); glEndList();
   glCallList(l+1); CHECK(ndc==2 && ndcv==9 && dcv.Count==6);
   glDisableClientState(GL_VERTEX_ARRAY); glColor4ub(255,255,255,255); glNormal3f(0,0,1);
   glNewList(0,GL_COMPILE); CHECK(glGetError()==GL_INVALID_VALUE);
   glEndList(); CHECK(glGetError()==GL_INVALID_OPERATION);
   glDeleteLists(l,2); CHECK(!glIsList(l)); ndc=0; glCallList(l); CHECK(ndc==0);
   PS2GL_FreeDeletedLists();
   glMatrixMode(GL_PROJECTION); glPopMatrix(); glMatrixMode(GL_MODELVIEW); glPopMatrix();
   r.DrawTransformed=NULL; r.DrawCompact=NULL; }
 /* stack underflow guarded */
 glPopMatrix(); CHECK(glGetError()==GL_STACK_UNDERFLOW);
 printf(fails?"%d failures\n":"ALL OK\n",fails); return fails;
}
