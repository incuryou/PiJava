// Private JAR admission helpers; included after endian readers and STL headers.
// Limits bound input and expanded payload, NOT total process/map memory.
struct ArchiveLoadLimits {
    size_t input_bytes, entry_bytes, total_bytes;
};
struct ArchiveLoadBudget {
    size_t expanded_bytes = 0;
};
static constexpr ArchiveLoadLimits kJarLoadLimits{32u*1024*1024,16u*1024*1024,64u*1024*1024};

// Transactional, chunked read: do not trust seek/tell, and preserve out on any
// size or I/O failure. The extra chunk is stack-only and is never retained.
static bool read_stream_bounded(std::istream& in, std::vector<uint8_t>& out,
        size_t limit, std::string& err, uint64_t size_hint=0, std::filebuf* file=nullptr) {
    err.clear();
    std::vector<uint8_t> bytes;
    // Custom helper policies must also fit the destination container contract.
    if(limit>bytes.max_size()) {err="cannot read JAR: input limit exceeds vector capacity";return false;}
    char chunk[8192];
    for (;;) {
        in.read(chunk,sizeof(chunk));
        const auto count=in.gcount();
        if(in.bad() || (in.fail() && !in.eof())) {
            err="cannot read JAR: I/O failure"; return false;
        }
        const size_t n=static_cast<size_t>(count);
        if(n>limit-bytes.size()) {
            err="JAR resource budget exceeded: input bytes"; return false;
        }
        // Never use a size hint to admit, reject, truncate or skip an I/O.
        // Only speculate after seeing >64 KiB; small files and arbitrary
        // streams keep the original path. The Switch launcher already has
        // a regular-file stamp. Desktop filebuf can hint the bytes left.
        if(n && bytes.size()>=64*1024 && bytes.size()==bytes.capacity()) {
            if(bytes.size()==64*1024 && !size_hint && file) {
                const auto left=file->in_avail();
                if(left>0 && uint64_t(left)<=limit-bytes.size()-n)
                    size_hint=bytes.size()+n+size_t(left);
            }
            // Avoid a large speculative allocation if a stamped file has
            // shrunk: require actual progress before trusting a larger hint.
            if(size_hint>128*1024 && size_hint<=limit && size_hint/16<=bytes.size()) {
                bytes.reserve(size_t(size_hint));size_hint=0;
            }
        }
        // A growing file can outlive a stale hint. Do not let doubling an
        // irregular capacity cross the input budget.
        if(n>bytes.capacity()-bytes.size() && bytes.capacity()>limit/2)
            bytes.reserve(limit);
        bytes.insert(bytes.end(),chunk,chunk+n);
        if(in.eof()) {out.swap(bytes);return true;}
    }
}
static bool read_jar(const std::string& path, std::vector<uint8_t>& out, std::string& err, uint64_t size_hint=0) {
    std::ifstream in(path,std::ios::binary);
    if(!in) {err="cannot read JAR: "+path;return false;}
    return read_stream_bounded(in,out,kJarLoadLimits.input_bytes,err,size_hint,in.rdbuf());
}

static uint32_t crc32(const uint8_t* data, size_t n);
// P11 (0.2.125): tolerant reading of damaged archives. The strict reader below
// runs first for every archive; tolerance is consulted only after it rejected
// the archive, so a valid ZIP keeps the original path and identical output.
struct ZipTolerance {
    std::vector<std::string> crc_bad, name_fixed;
};
struct ZipRecoveryReport {
    std::string mode, strict_error;
    unsigned entries = 0;
    std::vector<std::string> crc_bad, name_fixed;
    size_t scan_stop = 0;
};
static ZipRecoveryReport g_zip_recovery;
static bool zip_name_has_high(const std::string& s) {
    return std::any_of(s.begin(),s.end(),[](unsigned char c){return c>=128;});
}
static bool zip_valid_utf8(const std::string& s) {
    for(size_t i=0;i<s.size();) {
        unsigned char c=(unsigned char)s[i];
        if(c<0x80){++i;continue;}
        size_t n=(c>>5)==6?1:(c>>4)==14?2:(c>>3)==30?3:0;
        if(!n || n>=s.size()-i)return false;
        for(size_t k=1;k<=n;++k)if((((unsigned char)s[i+k])>>6)!=2)return false;
        i+=n+1;
    }
    return true;
}
// Accept only a filename *encoding* disagreement: the UTF-8 flag differs and
// the name carries non-ASCII bytes. Either the bytes are identical, or one
// side is legacy (not valid UTF-8, e.g. GBK) and the ASCII prefix/suffix
// around the non-ASCII run agree. ASCII-only byte differences stay fatal.
static bool zip_encoding_only_mismatch(const std::string& central, const std::string& local, uint16_t flag_diff) {
    if(!(flag_diff & 0x0800) || (flag_diff & ~0x0800))return false;
    if(!zip_name_has_high(central) && !zip_name_has_high(local))return false;
    if(central==local)return true;
    if(zip_valid_utf8(central) && zip_valid_utf8(local))return false;
    auto first_high=[](const std::string& s){size_t i=0;while(i<s.size()&&(unsigned char)s[i]<128)++i;return i;};
    auto last_high=[](const std::string& s){size_t i=s.size();while(i>0&&(unsigned char)s[i-1]<128)--i;return s.size()-i;};
    size_t a=first_high(central),b=first_high(local),c=last_high(central),d=last_high(local);
    if(a!=b || c!=d || a==central.size() || b==local.size())return false;
    return central.compare(0,a,local,0,b)==0 && central.compare(central.size()-c,c,local,local.size()-d,d)==0;
}
static bool unzip_strict(const std::vector<uint8_t>& zip, std::unordered_map<std::string, std::vector<uint8_t>>& out, std::string& err,
        const ArchiveLoadLimits& limits, ArchiveLoadBudget& budget, ZipTolerance* tol=nullptr) {
    auto fail = [&](const std::string& why) { err=why; return false; };
    err.clear();
    if(zip.size()>limits.input_bytes)return fail("JAR resource budget exceeded: input bytes");
    if(budget.expanded_bytes>limits.total_bytes)return fail("JAR resource budget exceeded: expanded bytes");
    size_t remaining=limits.total_bytes-budget.expanded_bytes;
    if(zip.size()>=20&&ru32le(zip.data())==0x10201a7a&&ru32le(zip.data()+16)==12)return fail("Symbian SIS/SISX package is not a Java JAR (renamed extension)");
    if(zip.size()<22)return fail("zip end directory missing");
    size_t eocd=zip.size(),first=zip.size()>65557?zip.size()-65557:0;
    // Find an end record whose comment and directory end at the declared bounds.
    for(size_t pos=zip.size()-22;;--pos) {
        if(ru32le(&zip[pos])==0x06054b50 && pos+22+ru16le(&zip[pos+20])==zip.size()) {
            uint64_t end=(uint64_t)ru32le(&zip[pos+16])+ru32le(&zip[pos+12]);
            if(end==pos){eocd=pos;break;}
        }
        if(pos==first)break;
    }
    if(eocd==zip.size())return fail("zip end directory invalid or ZIP64 unsupported");
    uint16_t count=ru16le(&zip[eocd+10]);
    if(ru16le(&zip[eocd+4]) || ru16le(&zip[eocd+6]) || count!=ru16le(&zip[eocd+8]))return fail("zip split archive unsupported");
    if(count==0xffff)return fail("zip ZIP64 unsupported");
    size_t pos=ru32le(&zip[eocd+16]);
    std::unordered_map<std::string,std::vector<uint8_t>> extracted;
    for(unsigned entry=0;entry<count;++entry) {
        if(pos>eocd || eocd-pos<46 || ru32le(&zip[pos])!=0x02014b50)return fail("zip central header truncated");
        uint16_t flags=ru16le(&zip[pos+8]),method=ru16le(&zip[pos+10]);
        uint32_t crc=ru32le(&zip[pos+16]),csize=ru32le(&zip[pos+20]),usize=ru32le(&zip[pos+24]);
        size_t nlen=ru16le(&zip[pos+28]),elen=ru16le(&zip[pos+30]),clen=ru16le(&zip[pos+32]);
        if(nlen+elen+clen>eocd-pos-46)return fail("zip central name truncated");
        std::string name((const char*)&zip[pos+46],nlen);
        if(flags & (1|64))return fail("zip encryption unsupported: "+name);
        if(csize==0xffffffff || usize==0xffffffff || ru32le(&zip[pos+42])==0xffffffff)return fail("zip ZIP64 unsupported");
        if(ru16le(&zip[pos+34]))return fail("zip split entry unsupported");
        size_t local=ru32le(&zip[pos+42]),central=ru32le(&zip[eocd+16]);
        if(local>central || central-local<30 || ru32le(&zip[local])!=0x04034b50)return fail("zip local header invalid: "+name);
        size_t ln=ru16le(&zip[local+26]),le=ru16le(&zip[local+28]);
        if(ln+le>central-local-30)return fail("zip local name truncated: "+name);
        uint16_t flag_diff=ru16le(&zip[local+6])^flags;
        // ASCII filenames have identical bytes in UTF-8 and legacy ZIP encodings.
        // Some writers add bit 11 only to the central directory when repacking.
        bool ascii_name=std::all_of(name.begin(),name.end(),[](unsigned char c){return c<128;});
        if(ru16le(&zip[local+8])!=method || (flag_diff & ~0x0800) || ((flag_diff & 0x0800) && !ascii_name) ||
           std::string((const char*)&zip[local+30],ln)!=name) {
            // Tolerant mode: the central-directory name wins for a pure
            // filename-encoding disagreement; anything else is still fatal.
            if(!tol || ru16le(&zip[local+8])!=method ||
               !zip_encoding_only_mismatch(name,std::string((const char*)&zip[local+30],ln),flag_diff))
                return fail("zip header mismatch: "+name);
            tol->name_fixed.push_back(name);
        }
        size_t data=local+30+ln+le;
        if(csize>central-data)return fail("zip data truncated: "+name);
        // Charge every declared payload before allocating, even duplicate names
        // and discarded directory entries. Commit only after the entire ZIP passes.
        if(usize>limits.entry_bytes)return fail("JAR resource budget exceeded: entry bytes: "+name);
        if(usize>remaining)return fail("JAR resource budget exceeded: expanded bytes: "+name);
        remaining-=usize;
        // Central sizes locate data; descriptors may have either 12 or 16 bytes.
        std::vector<uint8_t> raw;
        if(method==0) {
            if(csize!=usize)return fail("zip stored size mismatch: "+name);
            raw.assign(zip.begin()+data,zip.begin()+data+csize);
        } else if(method==8) {
            raw.resize(usize?usize:1);
            unsigned long dlen=raw.size(),slen=csize;
            int rc=j2me_image::inflate_raw(raw.data(),&dlen,zip.data()+data,&slen);
            if(rc || dlen!=usize || slen!=csize)return fail("zip inflate mismatch: "+name);
            raw.resize(usize);
        } else return fail("zip method unsupported: "+std::to_string(method));
        if(crc32(raw.data(),raw.size())!=crc) {
            if(!tol)return fail("zip CRC mismatch: "+name);
            // Tolerant mode: index the rest; the damaged entry is left out so
            // the failure surfaces only when the game asks for it.
            tol->crc_bad.push_back(name);
            pos+=46+nlen+elen+clen;
            continue;
        }
        if(!name.empty() && name.back()!='/')extracted[name]=std::move(raw);
        pos+=46+nlen+elen+clen;
    }
    if(pos!=eocd)return fail("zip directory size mismatch");
    out=std::move(extracted);
    budget.expanded_bytes=limits.total_bytes-remaining;
    return true;
}
// Local-header scan for an archive whose central directory is missing
// (truncated download). Entries are taken in file order; an entry is admitted
// only with complete data, a finished deflate stream and a matching CRC/size.
// The scan stops at the first incomplete or unrecognized record.
static bool unzip_local_scan(const std::vector<uint8_t>& zip, std::unordered_map<std::string, std::vector<uint8_t>>& out,
        std::string& err, const ArchiveLoadLimits& limits, ArchiveLoadBudget& budget, ZipRecoveryReport& rep) {
    auto fail=[&](const std::string& why){err=why;return false;};
    size_t remaining=limits.total_bytes-budget.expanded_bytes;
    std::unordered_map<std::string,std::vector<uint8_t>> extracted;
    size_t pos=0; unsigned taken=0;
    while(zip.size()-pos>=30 && ru32le(&zip[pos])==0x04034b50) {
        uint16_t flags=ru16le(&zip[pos+6]),method=ru16le(&zip[pos+8]);
        uint32_t crc=ru32le(&zip[pos+14]),csize=ru32le(&zip[pos+18]),usize=ru32le(&zip[pos+22]);
        size_t ln=ru16le(&zip[pos+26]),le=ru16le(&zip[pos+28]);
        if(ln+le>zip.size()-pos-30)break;
        std::string name((const char*)&zip[pos+30],ln);
        if(flags & (1|64))break;
        if(csize==0xffffffff || usize==0xffffffff)break;
        size_t data=pos+30+ln+le,used=0;
        std::vector<uint8_t> raw;
        if(method==8) {
            unsigned long dlen=0,slen=zip.size()-data;
            if(j2me_image::inflate_raw(nullptr,&dlen,zip.data()+data,&slen))break; // truncated or corrupt stream
            if(dlen>limits.entry_bytes)return fail("JAR resource budget exceeded: entry bytes: "+name);
            if(dlen>remaining)return fail("JAR resource budget exceeded: expanded bytes: "+name);
            raw.resize(dlen?dlen:1);
            unsigned long dlen2=raw.size(),slen2=slen;
            if(j2me_image::inflate_raw(raw.data(),&dlen2,zip.data()+data,&slen2) || dlen2!=dlen || slen2!=slen)break;
            raw.resize(dlen); used=slen;
        } else if(method==0 && (flags & 8) && csize==0 && usize==0) {
            // Stored entry with unknown length: accept only a signed descriptor
            // whose sizes equal the distance and whose CRC matches the bytes.
            bool found=false;
            for(size_t q=data;zip.size()-q>=16;++q) {
                if(ru32le(&zip[q])!=0x08074b50)continue;
                const size_t len=q-data;
                if(ru32le(&zip[q+8])!=len || ru32le(&zip[q+12])!=len || crc32(zip.data()+data,len)!=ru32le(&zip[q+4]))continue;
                if(len>limits.entry_bytes)return fail("JAR resource budget exceeded: entry bytes: "+name);
                if(len>remaining)return fail("JAR resource budget exceeded: expanded bytes: "+name);
                raw.assign(zip.begin()+data,zip.begin()+q); used=len; found=true; break;
            }
            if(!found)break;
        } else if(method==0) {
            if(csize!=usize || csize>zip.size()-data)break;
            if(usize>limits.entry_bytes)return fail("JAR resource budget exceeded: entry bytes: "+name);
            if(usize>remaining)return fail("JAR resource budget exceeded: expanded bytes: "+name);
            raw.assign(zip.begin()+data,zip.begin()+data+csize); used=csize;
        } else break;
        size_t next=data+used;
        uint32_t want_crc=crc,want_size=usize;
        if(zip.size()-next>=16 && ru32le(&zip[next])==0x08074b50) {
            want_crc=ru32le(&zip[next+4]); want_size=ru32le(&zip[next+12]); next+=16;
        } else if((flags & 8) && zip.size()-next>=12 && !(zip.size()-next>=4 &&
                  (ru32le(&zip[next])==0x04034b50 || ru32le(&zip[next])==0x02014b50))) {
            want_crc=ru32le(&zip[next]); want_size=ru32le(&zip[next+8]); next+=12;
        }
        if((flags & 8) && want_crc==0 && want_size==0) {want_crc=crc;want_size=usize;}
        if(raw.size()!=want_size || crc32(raw.data(),raw.size())!=want_crc) {
            rep.crc_bad.push_back(name); pos=next; continue;
        }
        remaining-=raw.size();
        if(!name.empty() && name.back()!='/')extracted[name]=std::move(raw);
        ++taken; pos=next;
    }
    rep.scan_stop=pos;
    if(taken==0 || extracted.empty())return fail("zip local scan found no complete entry");
    out=std::move(extracted);
    budget.expanded_bytes=limits.total_bytes-remaining;
    rep.entries=taken;
    return true;
}
static bool zip_has_end_signature(const std::vector<uint8_t>& zip) {
    if(zip.size()<4)return false;
    size_t first=zip.size()>65557?zip.size()-65557:0;
    for(size_t pos=zip.size()-4;;--pos) {
        if(ru32le(&zip[pos])==0x06054b50)return true;
        if(pos==first)break;
    }
    return false;
}
static void zip_log_recovery(const ZipRecoveryReport& r) {
    std::string line="ZIPRECOVER mode="+r.mode+" entries="+std::to_string(r.entries)+
        " crc_bad="+std::to_string(r.crc_bad.size())+" name_fixed="+std::to_string(r.name_fixed.size())+
        " strict_error=\""+r.strict_error+"\"";
    if(r.mode=="local_scan")line+=" scan_stop="+std::to_string(r.scan_stop);
    log_line(line);
    for(const auto& n:r.crc_bad)log_line("ZIPRECOVER warning=crc_bad_entry_excluded name="+n);
    for(const auto& n:r.name_fixed)log_line("ZIPRECOVER warning=filename_encoding_mismatch using=central name="+n);
}
static bool unzip(const std::vector<uint8_t>& zip, std::unordered_map<std::string, std::vector<uint8_t>>& out, std::string& err,
        const ArchiveLoadLimits& limits, ArchiveLoadBudget& budget) {
    g_zip_recovery=ZipRecoveryReport{};
    const bool game_archive=&out==&VMS_CL(g_jar_files);
    if(unzip_strict(zip,out,err,limits,budget)){if(game_archive)p125zip::g_bad.clear();return true;}   // original path, unchanged
    const std::string strict=err;
    if(zip.size()>limits.input_bytes || budget.expanded_bytes>limits.total_bytes)return false;
    if(strict.rfind("JAR resource budget exceeded",0)==0)return false;
    ZipRecoveryReport rep; rep.strict_error=strict;
    std::unordered_map<std::string,std::vector<uint8_t>> recovered;
    ArchiveLoadBudget trial=budget; std::string why;
    bool ok=false;
    if(strict.rfind("zip CRC mismatch: ",0)==0 || strict.rfind("zip header mismatch: ",0)==0) {
        ZipTolerance tol;
        ok=unzip_strict(zip,recovered,why,limits,trial,&tol) && !recovered.empty();
        if(ok){rep.mode="central";rep.entries=unsigned(recovered.size());rep.crc_bad=tol.crc_bad;rep.name_fixed=tol.name_fixed;}
    } else if((strict=="zip end directory missing" || strict=="zip end directory invalid or ZIP64 unsupported") &&
              zip.size()>=30 && ru32le(zip.data())==0x04034b50 && !zip_has_end_signature(zip)) {
        ok=unzip_local_scan(zip,recovered,why,limits,trial,rep);
        if(ok)rep.mode="local_scan";
        else if(why.rfind("JAR resource budget exceeded",0)==0){err=why;return false;}
    }
    if(!ok){err=strict;return false;}
    out=std::move(recovered); budget=trial; err.clear();
    if(game_archive){
        p125zip::g_bad.clear();
        // A name that also exists intact (duplicate entry) is not "known damaged".
        for(const auto& n:rep.crc_bad)if(!out.count(n))p125zip::g_bad.insert(n);
    }
    g_zip_recovery=rep;
    zip_log_recovery(rep);
    return true;
}
// Test-only unlimited unzip. Production loaders (switch_host, desktop_host,
// jar_nested) must keep calling the overload that takes kJarLoadLimits.
// Do not add new production call sites to this three-argument entry.
static bool unzip(const std::vector<uint8_t>& zip,
        std::unordered_map<std::string,std::vector<uint8_t>>& out, std::string& err) {
    const size_t unlimited=std::numeric_limits<size_t>::max();
    ArchiveLoadBudget budget;
    return unzip(zip,out,err,{unlimited,unlimited,unlimited},budget);
}
