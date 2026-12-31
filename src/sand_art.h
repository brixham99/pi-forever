/* Procedural milestones. Coordinates are relative to the object's height:
   horizontal position is centred on x, and vertical position rises from ground. */
typedef struct { float x, g, h; } sand_art;

static void sa_ell(sand_art a, float u, float v, float rx, float ry, col c) {
    float cx=a.x+u*a.h, cy=a.g-v*a.h, ax=fmaxf(0.35f,rx*a.h), ay=fmaxf(0.35f,ry*a.h);
    for (int y=(int)floorf(cy-ay-1); y<=(int)ceilf(cy+ay+1); y++)
      for (int x=(int)floorf(cx-ax-1); x<=(int)ceilf(cx+ax+1); x++) {
        float dx=(x+0.5f-cx)/ax, dy=(y+0.5f-cy)/ay;
        float q=sqrtf(dx*dx+dy*dy);
        float cov=clampf((1-q)*fminf(ax,ay)+0.5f,0,1);
        if(cov>0) cv_blend(&C,x,y,c,cov);
      }
}
static void sa_poly(sand_art a, const float *p, int n, col c) {
    float xy[64];
    for(int i=0;i<n;i++){xy[2*i]=a.x+p[2*i]*a.h;xy[2*i+1]=a.g-p[2*i+1]*a.h;}
    cv_poly(&C,xy,n,c);
}
#define SAP(a,c,...) do { const float pts__[]={__VA_ARGS__}; sa_poly((a),pts__,(int)(sizeof pts__/sizeof pts__[0]/2),(c)); } while(0)
static void sa_line(sand_art a,float u,float v,float u2,float v2,float w,col c) {
    cv_line(&C,a.x+u*a.h,a.g-v*a.h,a.x+u2*a.h,a.g-v2*a.h,fmaxf(0.7f,w*a.h),c);
}
static void sa_rect(sand_art a,float u,float v,float w,float h,col c) {
    cv_rect(&C,a.x+u*a.h,a.g-(v+h)*a.h,w*a.h,h*a.h,c);
}

static const float SAND_HALF_WIDTH[19] = {
    .64f,.48f,.68f,.29f,.25f,.62f,.48f,.30f,.32f,
    .30f,.34f,.23f,.48f,.48f,.46f,
    .55f,.50f,.55f,.50f
};

static void sand_art_draw(int i,sand_art a) {
    col dark=rgb(0x293252,1), light=rgb(0xffedc7,1);
    col fur=rgb(0xe9ad78,1), pink=rgb(0xf0a4ad,1);
    if(i==0) { /* hamster: chubby side-on body, small ears, cheek pouches and paws */
        sa_ell(a,-.57f,.23f,.07f,.07f,pink);
        sa_ell(a,-.13f,.43f,.46f,.40f,fur);
        sa_ell(a,.02f,.86f,.12f,.14f,rgb(0xd99668,1));
        sa_ell(a,.29f,.84f,.11f,.13f,rgb(0xd99668,1));
        sa_ell(a,.02f,.85f,.065f,.08f,pink);
        sa_ell(a,.29f,.83f,.06f,.07f,pink);
        sa_ell(a,.23f,.53f,.34f,.34f,fur);
        sa_ell(a,.27f,.30f,.31f,.27f,rgb(0xffe0b5,1));
        sa_ell(a,-.25f,.04f,.14f,.04f,rgb(0xf4c69c,1));
        sa_ell(a,.30f,.04f,.13f,.04f,rgb(0xf4c69c,1));
        sa_ell(a,.31f,.62f,.045f,.058f,dark);
        sa_ell(a,.555f,.47f,.055f,.04f,rgb(0x8e5260,1));
        sa_ell(a,.39f,.43f,.08f,.045f,pink);
        sa_ell(a,.20f,.30f,.065f,.09f,rgb(0xd99668,1));
        sa_line(a,.43f,.40f,.63f,.43f,.018f,light);
        sa_line(a,.43f,.36f,.62f,.31f,.018f,light);
    } else if(i==1) { /* sitting cat with pointed ears and a curling tail */
        col c=rgb(0xa9a5df,1), shade=rgb(0x8580bf,1);
        float prevu=.15f,prevv=.07f;
        for(int j=1;j<=12;j++){
            float t=j/12.0f;
            float u=.15f+.30f*sinf(t*2.1f);
            float v=.07f+.48f*t*t;
            sa_line(a,prevu,prevv,u,v,.085f,shade);prevu=u;prevv=v;
        }
        sa_ell(a,-.02f,.34f,.28f,.34f,c);
        sa_ell(a,-.02f,.29f,.14f,.26f,rgb(0xd8d3f2,1));
        SAP(a,c,-.29f,.76f,-.26f,1.0f,-.08f,.85f);
        SAP(a,c,.08f,.85f,.25f,1.0f,.28f,.75f);
        sa_ell(a,0,.73f,.30f,.20f,c);
        sa_ell(a,-.14f,.045f,.13f,.045f,c);
        sa_ell(a,.13f,.045f,.13f,.045f,c);
        sa_ell(a,-.105f,.75f,.035f,.055f,dark);
        sa_ell(a,.105f,.75f,.035f,.055f,dark);
        SAP(a,pink,-.04f,.685f,.04f,.685f,0,.65f);
        sa_line(a,-.16f,.66f,-.43f,.69f,.015f,light);
        sa_line(a,.16f,.66f,.43f,.69f,.015f,light);
        sa_line(a,0,.89f,0,.83f,.035f,shade);
        sa_line(a,-.09f,.88f,-.075f,.83f,.03f,shade);
        sa_line(a,.09f,.88f,.075f,.83f,.03f,shade);
    } else if(i==2) { /* standing dog, wagging tail, floppy ear and long muzzle */
        col c=rgb(0xd9b18c,1), ear=rgb(0xa87862,1);
        sa_line(a,-.43f,.53f,-.61f,.77f,.10f,c);
        sa_rect(a,-.43f,.02f,.13f,.43f,ear);
        sa_rect(a,.18f,.02f,.13f,.43f,ear);
        sa_ell(a,-.10f,.46f,.40f,.23f,c);
        sa_rect(a,-.30f,0,.13f,.43f,c);
        sa_rect(a,.30f,0,.12f,.45f,c);
        sa_ell(a,-.20f,.0f?0:.035f,.12f,.035f,c);
        sa_ell(a,.38f,.035f,.10f,.035f,c);
        SAP(a,c,.15f,.43f,.23f,.88f,.45f,.83f,.45f,.36f);
        sa_ell(a,.34f,.80f,.19f,.20f,c);
        sa_ell(a,.53f,.73f,.15f,.10f,light);
        sa_ell(a,.64f,.76f,.04f,.045f,dark);
        sa_ell(a,.38f,.86f,.032f,.038f,dark);
        sa_ell(a,.22f,.72f,.09f,.22f,ear);
        sa_line(a,.20f,.61f,.43f,.57f,.055f,rgb(0x78bdb4,1));
    } else if(i==3) { /* person */
        col skin=rgb(0xe8bf9d,1), shirt=rgb(0x79b8b0,1), pants=rgb(0x8c94cd,1);
        sa_line(a,-.08f,.46f,-.11f,.06f,.12f,pants);
        sa_line(a,.08f,.46f,.12f,.06f,.12f,pants);
        sa_ell(a,-.13f,.03f,.10f,.03f,rgb(0xc7a7a0,1));
        sa_ell(a,.14f,.03f,.10f,.03f,rgb(0xc7a7a0,1));
        sa_line(a,-.13f,.73f,-.24f,.48f,.085f,shirt);
        sa_line(a,.13f,.73f,.24f,.61f,.085f,shirt);
        sa_line(a,.24f,.61f,.25f,.48f,.07f,skin);
        sa_ell(a,-.24f,.45f,.04f,.04f,skin);
        SAP(a,shirt,-.15f,.77f,.15f,.77f,.13f,.40f,-.13f,.40f);
        sa_ell(a,0,.73f,.15f,.07f,shirt);
        sa_ell(a,0,.89f,.105f,.11f,skin);
        sa_ell(a,-.015f,.955f,.10f,.045f,rgb(0x806d78,1));
    } else if(i==4) { /* traditional street lamp */
        col c=rgb(0x83b7bd,1);
        sa_rect(a,-.13f,0,.26f,.035f,c);
        SAP(a,c,-.08f,.035f,.08f,.035f,.035f,.16f,-.035f,.16f);
        sa_rect(a,-.025f,.12f,.05f,.72f,c);
        sa_ell(a,0,.48f,.05f,.025f,c);
        sa_line(a,-.13f,.73f,.13f,.73f,.035f,c);
        SAP(a,rgb(0xf3d99a,1),-.09f,.78f,.09f,.78f,.13f,.92f,-.13f,.92f);
        sa_line(a,-.13f,.92f,-.09f,.78f,.025f,c);
        sa_line(a,.13f,.92f,.09f,.78f,.025f,c);
        sa_line(a,0,.91f,0,.79f,.018f,c);
        sa_rect(a,-.10f,.755f,.20f,.03f,c);
        SAP(a,c,-.17f,.92f,.17f,.92f,0,.98f);
        sa_rect(a,-.018f,.97f,.036f,.03f,c);
    } else if(i==5) { /* double-decker bus */
        col c=rgb(0xdc8585,1);
        sa_rect(a,-.56f,.10f,1.12f,.84f,c);
        sa_ell(a,-.51f,.90f,.11f,.10f,c);
        sa_ell(a,.51f,.90f,.11f,.10f,c);
        sa_rect(a,-.51f,.85f,1.02f,.15f,c);
        sa_rect(a,-.61f,.15f,.05f,.75f,c);
        sa_rect(a,.56f,.15f,.05f,.75f,c);
        for(int row=0;row<2;row++)for(int j=0;j<5;j++)
            sa_rect(a,-.53f+j*.215f,.58f? (row? .58f:.25f):0,.17f,.25f,rgb(0x354465,1));
        sa_rect(a,-.61f,.51f,1.22f,.045f,light);
        for(int j=-1;j<=1;j+=2){
            sa_ell(a,j*.36f,.12f,.12f,.12f,dark);
            sa_ell(a,j*.36f,.12f,.05f,.05f,rgb(0xb7bfd0,1));
        }
    } else if(i==6) { /* apartment block with balconies */
        col c=rgb(0xc9a08e,1);
        sa_rect(a,-.47f,.91f,.94f,.05f,rgb(0xa9807b,1));
        sa_rect(a,-.43f,0,.86f,.91f,c);
        sa_rect(a,-.28f,.96f,.09f,.04f,c);
        for(int r=0;r<5;r++)for(int j=0;j<3;j++){
            float u=-.35f+j*.26f,v=.13f+r*.15f;
            sa_rect(a,u,v,.17f,.10f,rgb(0x3d4c70,1));
            sa_rect(a,u-.025f,v-.025f,.22f,.025f,light);
        }
        sa_rect(a,-.055f,0,.11f,.10f,dark);
    } else if(i==7) { /* office tower */
        col c=rgb(0x80a8c8,1);
        sa_rect(a,-.27f,0,.54f,.91f,c);
        sa_rect(a,-.20f,.91f,.40f,.05f,c);
        sa_rect(a,-.025f,.96f,.05f,.04f,c);
        sa_rect(a,.17f,0,.10f,.91f,rgb(0x668aae,1));
        for(int r=0;r<12;r++)for(int j=0;j<4;j++)
            sa_rect(a,-.22f+j*.115f,.10f+r*.066f,.075f,.042f,
                    (r+j)%4==0?rgb(0xe6d6a7,1):rgb(0x354669,1));
        sa_rect(a,-.07f,0,.14f,.075f,dark);
    } else if(i==8) { /* stepped skyscraper with a spire */
        col c=rgb(0x9a91cc,1), side=rgb(0x7770aa,1);
        sa_rect(a,-.31f,0,.62f,.12f,side);
        sa_rect(a,-.24f,.12f,.48f,.43f,c);
        sa_rect(a,-.17f,.55f,.34f,.20f,c);
        sa_rect(a,-.10f,.75f,.20f,.12f,c);
        SAP(a,c,-.06f,.87f,.06f,.87f,0,1.0f);
        for(int r=0;r<7;r++)for(int j=0;j<4;j++)
            sa_rect(a,-.19f+j*.105f,.16f+r*.053f,.045f,.032f,rgb(0xe0d3b0,1));
        for(int r=0;r<3;r++)for(int j=0;j<3;j++)
            sa_rect(a,-.12f+j*.095f,.58f+r*.05f,.04f,.028f,dark);
        sa_line(a,0,.77f,0,.85f,.035f,dark);
    } else if(i==9) { /* Tring: church tower and clock */
        col c=rgb(0xc7b394,1);
        sa_rect(a,-.28f,0,.40f,.38f,c);
        SAP(a,rgb(0x9d8c91,1),-.30f,.38f,.14f,.38f,-.08f,.60f);
        sa_rect(a,.04f,0,.22f,.65f,c);
        SAP(a,rgb(0x9d8c91,1),.01f,.65f,.29f,.65f,.15f,1.0f);
        sa_ell(a,.15f,.52f,.065f,.065f,light);
        sa_line(a,.15f,.52f,.15f,.56f,.015f,dark);
        sa_rect(a,-.13f,0,.10f,.23f,dark);
    } else if(i==10) { /* Paris: Eiffel Tower */
        col c=rgb(0xd6a98d,1);
        SAP(a,c,-.32f,0,-.20f,0,-.035f,.72f,0,1.0f,.035f,.72f,.20f,0,.32f,0,.09f,.38f,-.09f,.38f);
        /* Draw separate legs and braces over a hollow-looking centre. */
    } else if(i==11) { /* Dubai: Burj Khalifa */
        col c=rgb(0x83b9c4,1);
        SAP(a,c,-.20f,0,.20f,0,.18f,.25f,.12f,.25f,.11f,.43f,.065f,.44f,.06f,.62f,.025f,.63f,.02f,.80f,0,1.0f,-.02f,.80f,-.03f,.68f,-.07f,.68f,-.08f,.50f,-.13f,.49f,-.14f,.30f,-.19f,.28f);
        sa_line(a,0,.03f,0,.80f,.025f,rgb(0xb6d9d8,1));
    } else if(i==12) { /* Hong Kong skyline */
        col c=rgb(0xa69acb,1);
        sa_rect(a,-.46f,0,.20f,.55f,rgb(0x818fbe,1));
        sa_rect(a,.23f,0,.22f,.66f,rgb(0x818fbe,1));
        SAP(a,c,-.23f,0,.20f,0,.20f,.88f,-.23f,.65f);
        sa_line(a,.16f,.85f,.16f,1, .025f,c);
        sa_line(a,-.20f,.04f,.17f,.64f,.025f,dark);
        sa_line(a,.17f,.04f,-.20f,.64f,.025f,dark);
        sa_line(a,-.20f,.55f,.17f,.84f,.025f,dark);
        for(int r=0;r<5;r++){sa_rect(a,-.41f,.08f+r*.09f,.10f,.025f,light);sa_rect(a,.29f,.08f+r*.11f,.10f,.025f,light);}
    } else if(i==13) { /* Wellington cable car on a hill */
        col hill=rgb(0x789f96,1);
        SAP(a,hill,-.48f,0,.48f,0,.48f,.48f,-.48f,.03f);
        SAP(a,rgb(0xd89b91,1),-.28f,.19f,.25f,.68f,.25f,.96f,.18f,1.0f,-.28f,.57f);
        for(int j=0;j<3;j++){
            float u=-.23f+j*.15f,v=.34f+j*.14f;
            SAP(a,dark,u,v,u+.10f,v+.09f,u+.10f,v+.23f,u,v+.14f);
        }
        sa_ell(a,-.20f,.15f,.06f,.06f,dark);
        sa_ell(a,.18f,.51f,.06f,.06f,dark);
    } else if(i==14) { /* Moon */
        sa_ell(a,0,.50f,.46f,.50f,rgb(0xe4dfc3,1));
        sa_ell(a,-.15f,.66f,.12f,.11f,rgb(0xc1bead,1));
        sa_ell(a,.17f,.48f,.15f,.15f,rgb(0xc1bead,1));
        sa_ell(a,-.12f,.26f,.09f,.08f,rgb(0xc1bead,1));
    } else if(i==15) { /* Sun */
        col ray=rgb(0xffd24a,1);
        for(int k=0;k<12;k++){
            float ang=k*3.14159265f/6.0f;
            float c=cosf(ang), sn=sinf(ang);
            sa_line(a,c*.40f,.50f+sn*.40f,c*.54f,.50f+sn*.54f,.045f,ray);
        }
        sa_ell(a,0,.50f,.36f,.36f,rgb(0xffe27a,1));
        sa_ell(a,-.08f,.58f,.10f,.08f,rgb(0xfff3b0,1));
    } else if(i==16) { /* Jupiter: banded disk */
        sa_ell(a,0,.50f,.46f,.46f,rgb(0xe2c39a,1));
        sa_rect(a,-.40f,.62f,.80f,.08f,rgb(0xc48a62,1));
        sa_rect(a,-.42f,.46f,.84f,.07f,rgb(0xb56b4a,1));
        sa_rect(a,-.38f,.32f,.76f,.07f,rgb(0xd7a878,1));
        sa_ell(a,.16f,.40f,.08f,.05f,rgb(0xc45b45,1));
    } else if(i==17) { /* Voyager 2: small probe with a dish */
        sa_line(a,0,.08f,0,.42f,.035f,rgb(0xc9d6ff,1));
        sa_rect(a,-.16f,.28f,.32f,.22f,rgb(0xd9dee8,1));
        sa_ell(a,0,.72f,.34f,.16f,rgb(0xe8eef8,1));
        sa_ell(a,0,.70f,.22f,.09f,rgb(0x8ea0c8,1));
        sa_line(a,0,.62f,0,.78f,.025f,rgb(0xf4f7ff,1));
        sa_line(a,-.16f,.38f,-.42f,.22f,.025f,rgb(0xc9d6ff,1));
        sa_line(a,.16f,.38f,.42f,.22f,.025f,rgb(0xc9d6ff,1));
    } else { /* Proxima Centauri: red dwarf */
        col ray=rgb(0xff6b4a,1);
        for(int k=0;k<8;k++){
            float ang=k*3.14159265f/4.0f + .2f;
            float c=cosf(ang), sn=sinf(ang);
            sa_line(a,c*.32f,.50f+sn*.32f,c*.48f,.50f+sn*.48f,.04f,ray);
        }
        sa_ell(a,0,.50f,.30f,.30f,rgb(0xff5a3c,1));
        sa_ell(a,-.06f,.58f,.09f,.07f,rgb(0xffb199,1));
    }
}

/* Eiffel Tower uses separate shapes so its arch remains truly transparent. */
static void sand_eiffel(sand_art a) {
    col c=rgb(0xd6a98d,1);
    sa_line(a,-.29f,0,-.10f,.38f,.075f,c);
    sa_line(a,.29f,0,.10f,.38f,.075f,c);
    sa_line(a,-.10f,.38f,-.035f,.72f,.06f,c);
    sa_line(a,.10f,.38f,.035f,.72f,.06f,c);
    sa_line(a,-.035f,.72f,0,.99f,.045f,c);
    sa_line(a,.035f,.72f,0,.99f,.045f,c);
    sa_rect(a,-.21f,.23f,.42f,.045f,c);
    sa_rect(a,-.14f,.38f,.28f,.045f,c);
    sa_rect(a,-.07f,.70f,.14f,.04f,c);
    sa_line(a,-.10f,.40f,.055f,.68f,.025f,c);
    sa_line(a,.10f,.40f,-.055f,.68f,.025f,c);
}

static void draw_sand_silhouette_style(int i,float x,float ground,float h,int outline) {
    if(!isfinite(x)||!isfinite(ground)||!isfinite(h)||h<1) return;
    if(i < 0 || i >= 19) return;
    /* Skip icons whose centre is well outside the panel before converting to int. */
    if(x < -2000.0f || x > (float)W + 2000.0f) return;
    sand_art a={x,ground,h};
    static uint8_t *scratch;
    if(!scratch) {
        scratch=calloc((size_t)W*H,4);
        if(!scratch) return;
    }
    int half=(int)ceilf((SAND_HALF_WIDTH[i]+.12f)*h)+4;
    int x0=(int)floorf(x)-half,x1=(int)ceilf(x)+half;
    int y0=(int)floorf(ground-h)-4,y1=(int)ceilf(ground)+4;
    if(ground>500 && y0<278)y0=278;
    if(x0<0)x0=0;
    if(x0<40)x0=40;
    if(x1>624)x1=624;
    if(y0<0)y0=0;
    if(x1>=W)x1=W-1;
    if(y1>=H)y1=H-1;
    if(x0>x1||y0>y1) return;
    for(int y=y0;y<=y1;y++)memset(scratch+((size_t)y*W+x0)*4,0,(size_t)(x1-x0+1)*4);
    uint8_t *saved=C.p; C.p=scratch;
    if(i==10)sand_eiffel(a);else sand_art_draw(i,a);
    C.p=saved;
    for(int y=y0;y<=y1;y++)for(int xx=x0;xx<=x1;xx++){
        uint8_t *p=scratch+((size_t)y*W+xx)*4;
        if(!p[3])continue;
        col c={p[0]/255.0f,p[1]/255.0f,p[2]/255.0f,p[3]/255.0f};
        if(outline && i != 16){
            int edge=0;
            const int dx[4]={-2,2,0,0},dy[4]={0,0,-2,2};
            for(int k=0;k<4;k++){
                int nx=xx+dx[k],ny=y+dy[k];
                if(nx<x0||nx>x1||ny<y0||ny>y1||scratch[((size_t)ny*W+nx)*4+3]<80)edge=1;
            }
            c=rgb(0xb8c8f0,edge?.65f:.07f);
        }
        cv_blend(&C,xx,y,c,1);
    }
}
#undef SAP
