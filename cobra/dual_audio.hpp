#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

// CBR2 World B. Physical 2048-byte sectors, including the APA gaps.
// Keep the original mux, timestamps, ADX length, video and English text.
namespace cobra {
struct DualAudio {
    struct Clip { unsigned id,us,end,jp,limit,sub,jsub; };
    static constexpr Clip clips[]={
    {10011,1600805,1607790,1361737,1368703,1600804,1361736},
    {10012,1607824,1612253,1368737,1373166,1607823,1368736},
    {10014,1613072,1616208,1373985,1377121,1613071,1373984},
    {10015,1616214,1622140,1377131,1383039,1616213,1377130},
    {10016,1622174,1625522,1383073,1386421,1622173,1383072},
    {10018,1626015,1631899,1386914,1392798,1626014,1386913},
    {10019,1631932,1636415,1392831,1397318,0,0},
    {10021,1637981,1643578,1398884,1404535,1637980,1398883},
    {10022,1643612,1649855,1404569,1410812,1643611,1404568},
    {10023,1649920,1650704,1410877,1411661,0,0},
    {10024,1650705,1651792,1411662,1412749,1650704,1411661},
    {10025,1651802,1657258,1412759,1418278,1651801,1412758},
    {10026,1657292,1663837,1418312,1424857,1657291,1418311},
    {10027,1663870,1665553,1424890,1426573,0,0},
    {10028,1665554,1669469,1426574,1430489,1665553,1426573},
    {10029,1669502,1674006,1430522,1435027,0,0},
    {10031,1675574,1680619,1436653,1441724,1675573,1436652},
    {10032,1680637,1684703,1441742,1445808,1680636,1441741},
    {10033,1684720,1685421,1445825,1446527,0,0},
    {10034,1685422,1690977,1446528,1452083,1685421,1446527},
    {10035,1691011,1695089,1452597,1456707,1691010,1452596},
    {10036,1695123,1698320,1456741,1459938,1695122,1456740},
    {10037,1698329,1699530,1459947,1461148,0,0},
    {10038,1699531,1704557,1461149,1466175,1699530,1461148},
    {10039,1704590,1709095,1466208,1470713,0,0},
    {10041,1710661,1716683,1472279,1478300,1710660,1472278},
    {10042,1716717,1720102,1478334,1481719,1716716,1478333},
    {10043,1720119,1721546,1481736,1483163,0,0},
    {10044,1721547,1726014,1483164,1487631,1721546,1483163},
    {10045,1726048,1732030,1487665,1493611,1726047,1487664},
    {10046,1732064,1737701,1494125,1499762,1732063,1494124},
    {10047,1737734,1739434,1500275,1501975,0,0},
    {10048,1739435,1742035,1501976,1504576,1739434,1501975},
    {10051,1743150,1752374,1505691,1514972,1743149,1505690},
    {10052,1752408,1756006,1515006,1518604,1752407,1515005},
    {10054,1756726,1758872,1519324,1521470,1756725,1519323},
    {10055,1758878,1763390,1521476,1526038,1758877,1521475},
    {10056,1763400,1767571,1526048,1530219,1763399,1526047},
    {10057,1767605,1769878,1530253,1532526,1767604,1530252},
    {10058,1769883,1771211,1532531,1533859,0,0},
    {10059,1771212,1774771,1533860,1537419,1771211,1533859},
    {11045,1816954,1817624,1572465,1573111,0,0},
    {11057,1822547,1824820,1574944,1577217,0,0},
    {110012,1905830,1910237,1848408,1852815,1905829,1848407},
    {110022,1911041,1917291,1858084,1864334,1911040,1858083},
    {110023,1917356,1918126,1864399,1865169,0,0},
    {110034,1918145,1923686,1869672,1875213,1918144,1869671},
    {110035,1923720,1927801,1875247,1879359,1923719,1875246},
    {110044,1927835,1932287,1883874,1888326,1927834,1883873},
    {110045,1932321,1938309,1888360,1894312,1932320,1888359},
    {110046,1938343,1943945,1894826,1900428,1938342,1894825},
    {110047,1943978,1945663,1900941,1902626,0,0},
    {110048,1945664,1948249,1902627,1905212,1945663,1902626},
    {90010000,2029271,2041448,1948866,1961752,0,0},
    {90010001,2041448,2052449,1961752,1972754,0,0},
    {90010003,2052449,2063869,1972754,1984198,0,0},
    {90010010,2063869,2075119,1984198,1995507,0,0},
    {90010011,2075119,2086361,1995507,2006749,0,0},
    {90010012,2086361,2097682,2006749,2018062,0,0},
    {90010100,2097682,2109031,2018062,2029271,0,0},
    {11019,1803677,1808159,1392831,1397318,0,0},
    {11029,1809870,1814353,1430522,1435027,0,0},
    };
    static constexpr unsigned voiceUS=0x80431800u/2048+26;
    using Read=int(*)(void*,uint32_t,void*);
    Read read=nullptr;
    void* disk=nullptr;
    bool trace=false;
    std::vector<uint8_t> block;
    unsigned cached=~0u,next=0;
    const Clip* current=nullptr;
    static unsigned word(const uint8_t* p) {
        uint32_t v; std::memcpy(&v,p,4); return v;
    }
    const uint8_t* sector(unsigned n) {
        if(cached!=n/32) {
            cached=~0u;
            if(read(disk,n/32,block.data()))return nullptr;
            cached=n/32;
        }
        return block.data()+2048*(n%32);
    }
    bool init(void* d,Read fn,bool log) {
        disk=d;read=fn;trace=log;block.resize(65536);
        auto p=sector(voiceUS-6);
        if(!p || std::memcmp(p+137,"VOICE",5) || std::memcmp(p+175,"VOICE_US",8))return false;
        if(trace)std::fprintf(stderr,"[Dual] Japanese audio, English subtitles\n");
        return true;
    }
    static bool audio(const uint8_t* p) {
        return word(p)==0xba010000 && word(p+12)==0xc0010000 && p[18]==0x40 && p[19]==4 && (p[20]&0xf1)==0x21;
    }
    static unsigned size(const uint8_t* p) {return (unsigned(p[16])<<8)+p[17];}
    static unsigned pts(const uint8_t* p) {
        return ((unsigned(p[20])&14)<<29)|(unsigned(p[21])<<22)|((unsigned(p[22])&254)<<14)|(unsigned(p[23])<<7)|(p[24]>>1);
    }
    const uint8_t* packet(const Clip& c,unsigned ts) {
        if(current!=&c || !ts) {
            current=&c; next=c.jp;
            if(trace)std::fprintf(stderr,"[Dual] movie %u\n",c.id);
        }
        // Usually sequential. Rewind on an out-of-order ATA read.
        for(int pass=0;pass<2;++pass) {
            while(next<c.limit) {
                auto p=sector(next++);
                if(!p)return nullptr;
                if(!audio(p))continue;
                if(pts(p)==ts)return p;
                if(pts(p)>ts)break;
            }
            next=c.jp;
        }
        return nullptr;
    }
    // The alternate World recaps start 99.5 and 101 ms into the main
    // trailers. Align to stereo ADX blocks, retaining the World header.
    std::vector<uint8_t> recap;
    unsigned recapId=0;
    bool recapPacket(const Clip& c,uint8_t* p) {
        if(recapId!=c.id){
            recapId=0;
            recap.clear();
            recap.reserve(1430694);
            for(unsigned n=c.jp;n<c.limit;++n){
                auto src=sector(n);
                if(!src)return false;
                if(!audio(src))continue;
                if(size(src)<7 || size(src)>2023)return false;
                recap.insert(recap.end(),src+25,src+18+size(src));
            }
            if(recap.size()!=1430694)return false;
            recapId=c.id;
            if(trace)std::fprintf(stderr,"[Dual] recap %u\n",c.id);
        }
        unsigned ts=pts(p),skip=ts?0:288;
        if(ts%2520 || size(p)<=7+skip || size(p)>2023)return false;
        size_t start=size_t(ts/2520)*2016+skip+36*(c.id==11019?199:202);
        auto bytes=size(p)-7-skip;
        if(start+bytes>recap.size())return false;
        std::memcpy(p+25+skip,recap.data()+start,bytes);
        return true;
    }
    struct Cue {unsigned a,b;};
    struct Lines {
        Cue cues[64]{};
        unsigned group[64]{},count=0,rows=0,offset=0;
        bool parse(const uint8_t* p) {
            if(!p || std::memcmp(p,"_SBT",4))return false;
            rows=word(p+24);offset=word(p+28);
            if(!rows || rows>64 || offset>2048-24*rows || offset<44)return false;
            for(unsigned i=0;i<rows;i++){
                auto r=p+offset+24*i;
                Cue c{word(r),word(r+4)};
                if(c.a>=c.b)return false;
                if(!count || c.a!=cues[count-1].a || c.b!=cues[count-1].b)cues[count++]=c;
                group[i]=count-1;
            }
            return true;
        }
    };
    void subtitle(const Clip& c,uint8_t* p) {
        Lines en,jp;
        if(!en.parse(p) || !jp.parse(sector(c.jsub)))return;
        const unsigned id=c.id%10000;
        // Two Japanese cues translated into one English block.
        int merge=id==12?2:id==14?0:id==15?2:id==44?0:id==51?0:-1;
        // Preserve the internal English line break when a single Japanese
        // caption spans two consecutive English blocks.
        int split=id==38?2:id==45?0:-1;
        if(int(en.count)!=int(jp.count)-(merge>=0)+(split>=0))return;
        Cue result[64]{};
        for(int i=0;i<int(en.count);++i){
            int j=i+(merge>=0 && i>merge)-(split>=0 && i>split);
            auto t=jp.cues[j];
            if(i==merge)t.b=jp.cues[j+1].b;
            if(split>=0 && (i==split || i==split+1)){
                auto cut=en.cues[split].b;
                if(cut<=t.a || cut+1>=t.b)return;
                if(i==split)t.b=cut;else t.a=cut+1;
            }
            result[i]=t;
        }
        for(unsigned i=0;i<en.rows;i++)
            std::memcpy(p+en.offset+24*i,&result[en.group[i]],8);
        if(trace)std::fprintf(stderr,"[Dual] subtitles %u rows=%u\n",c.id,en.rows);
    }
    void apply(unsigned base,uint8_t* buf) {
        if(base<=voiceUS+3 && base+32>voiceUS){
            for(unsigned i=0;i<4;i++){
                if(voiceUS+i<base || voiceUS+i>=base+32)continue;
                auto p=buf+(voiceUS+i-base)*2048;
                unsigned skip=i?0:68;
                if(auto src=sector(voiceUS+i-4))std::memcpy(p+skip,src+skip,2048-skip);
            }
            if(trace)std::fprintf(stderr,"[Dual] VOICE directory\n");
        }
        for(auto& c:clips){
            if(c.sub && c.sub>=base && c.sub<base+32)subtitle(c,buf+(c.sub-base)*2048);
            if(c.us>=base+32 || c.end<=base)continue;
            for(unsigned n=std::max(base,c.us);n<std::min(base+32,c.end);++n){
                auto p=buf+(n-base)*2048;
                if(!audio(p))continue;
                if(c.id==11019 || c.id==11029){
                    if(!recapPacket(c,p) && trace)std::fprintf(stderr,"[Dual] recap fallback %u\n",c.id);
                    continue;
                }
                auto ts=pts(p);
                auto src=packet(c,ts);
                unsigned skip=ts?0:288;
                if(!src || size(p)>2023 || size(p)<=7+skip || size(src)<size(p)){
                    if(trace)std::fprintf(stderr,"[Dual] fallback %u sector=%u\n",c.id,n);
                    continue;
                }
                std::memcpy(p+25+skip,src+25+skip,size(p)-7-skip);
            }
        }
    }
};
}
