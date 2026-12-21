#include "Meter.h"
#include <math.h>
@interface Monitor : NSView {
 SnowMeter m;
 double history[600][3],speed,pps,maxGap;
 unsigned index;
 BOOL running;
}
- (void)sample:(SnowMeter)s;
- (void)reset:(BOOL)enabled;
@end
static NSColor *tint(double r,double g,double b) {
 return [NSColor colorWithCalibratedRed:r green:g blue:b alpha:1];
}
static void caption(NSString *s,int x,int y,NSColor *color,int size) {
 NSDictionary *style=[NSDictionary dictionaryWithObjectsAndKeys:color,NSForegroundColorAttributeName,
  [NSFont systemFontOfSize:size],NSFontAttributeName,nil];
 [s drawAtPoint:NSMakePoint(x,y) withAttributes:style];
}
@implementation Monitor
- (BOOL)isFlipped {return YES;}
- (void)reset:(BOOL)enabled {
 running=enabled;
 memset(&m,0,sizeof m);
 memset(history,0,sizeof history);
 speed=pps=maxGap=index=0;
 [self setNeedsDisplay:YES];
}
- (void)sample:(SnowMeter)s {
 if(s.kind!=m.kind) [self reset:YES];
 double dt=s.time-m.time;
 if(m.time && dt>0 && s.bytes>=m.bytes) {
   double a=fmin(1,dt*3);
   speed+=a*((s.bytes-m.bytes)*8.0/dt/1000000-speed);
   pps+=a*((s.packets-m.packets)/dt-pps);
 }
 if(s.gap>maxGap) maxGap=s.gap;
 m=s;
 history[index][0]=speed;
 history[index][1]=m.kind==SnowAirPlay && m.time-m.pcm>.25 ? 0 : m.queue;
 history[index][2]=m.cpu;
 index=(index+1)%600;
 [self setNeedsDisplay:YES];
}
- (void)drawRect:(NSRect)rect {
 NSColor *white=[NSColor whiteColor],*gray=tint(.66,.74,.79),*green=tint(.33,.91,.60);
 NSColor *blue=tint(.35,.78,1),*gold=tint(1,.74,.32),*red=tint(1,.35,.26);
 [tint(.09,.13,.16) setFill];
 [[NSBezierPath bezierPathWithRoundedRect:[self bounds] xRadius:9 yRadius:9] fill];
 BOOL audio=m.pcm && m.time-m.pcm<.25;
 BOOL rx=m.rx && m.time-m.rx<.5;
 NSString *names[]={@"Монитор приёмника",@"AirPlay · RTP",@"DLNA · HTTP",@"Scream · UDP 4010",@"VBAN · UDP 6980"};
 caption(names[m.kind],14,9,white,15);
 caption(!running?@"Остановлен":audio?@"●  Поток PCM":rx?@"●  Приём данных":@"○  Ожидание",320,10,audio?green:gray,12);
 #define F(...) [NSString stringWithFormat:__VA_ARGS__]
 caption(m.rate?F(@"%s    •    PCM %d Гц / %d бит    •    стерео",m.peer,m.rate,m.bits):@"Ожидание аудиоформата",14,32,gray,12);
 for(int c=0;c<2;c++) {
   int y=57+23*c;
   double db=m.peak[c]>0 ? 20*log10(m.peak[c]) : -120;
   caption(c?@"R":@"L",14,y-2,white,12);
   for(int i=0;i<60;i++){
     NSColor *color=i>=57?red:i>=48?gold:green;
     [(i<60+db?color:tint(.18,.23,.26)) setFill];
     NSRectFill(NSMakeRect(34+i*5,y,4,13));
   }
   NSString *peak=db>=-60?F(@"%.1f",db):@"−∞";
   caption(F(@"%@   /   %@",peak,m.power[c]>0 && m.samples?F(@"%.1f",10*log10(m.power[c]/m.samples)):@"−∞"),343,y-2,white,11);
 }
 caption(@"−60                   −42                   −24                 −6   0       Пик / RMS дБFS",33,97,gray,10);
 caption(F(@"На пределе PCM  %llu     •     Срывов вывода  %llu",(unsigned long long)m.rails,(unsigned long long)m.gaps),14,115,m.gaps||m.rails?gold:gray,12);
 NSColor *colors[]={blue,green,gold};
 double scale[]={.1,100,100};
 for(int j=0;j<600;j++) for(int k=0;k<3;k++) scale[k]=fmax(scale[k],history[j][k]);
 NSString *values[]={F(@"%.2f Мбит/с",speed),F(@"%d / %d мс",m.kind==SnowAirPlay && !audio?0:m.queue,m.target),F(@"%.1f %%",m.cpu)};
 NSString *labels[]={@"Входящий поток",m.kind>=SnowHTTP?@"PCM / ёмкость":@"PCM / цель",@"ЦП приёмника"};
 for(int k=0;k<3;k++){
   int y=140+48*k;
   caption(labels[k],14,y,gray,11);
   caption(values[k],14,y+14,colors[k],14);
   [tint(.125,.18,.21) setFill]; NSRectFill(NSMakeRect(135,y,300,36));
   [colors[k] setStroke];
   NSBezierPath *p=[NSBezierPath bezierPath];
   for(int j=0;j<300;j++){
     int n=(index+j*2)%600;
     double v=fmax(history[n][k],history[(n+1)%600][k]);
     NSPoint pt=NSMakePoint(135+j,y+35-34*v/scale[k]);
     if(j) [p lineToPoint:pt]; else [p moveToPoint:pt];
   }
   [p stroke];
 }
 caption(F(@"ЦП Mac  %@         Последние ≈60 с  ·  автомасштаб",m.time&&m.system>=0?F(@"%.0f %%",m.system):@"—"),14,281,gray,11);
 caption(F(@"%@  %llu    •    %.0f/с    •    %.2f МБ",m.kind==SnowHTTP?@"Блоки HTTP":@"Пакеты",(unsigned long long)m.packets,pps,m.bytes/1e6),14,302,white,12);
 caption(m.rx?F(@"Последний приём  %.0f мс назад    •    Макс. пауза  %.0f мс",(m.time-m.rx)*1000,maxGap*1000):@"Данных пока нет",14,323,gray,12);
 NSString *loss=@"Ожидание потока";
 if(m.kind==SnowAirPlay) loss=F(@"Пропуски %llu   •   Опоздания %llu   •   Повторы запрошены %llu",m.missing,m.late,m.retry);
 if(m.kind==SnowHTTP) loss=@"TCP   •   Блоки чтения HTTP не измеряют потери пакетов";
 if(m.kind==SnowScream) loss=@"Scream   •   Номеров пакетов нет, потери неизвестны";
 if(m.kind==SnowVBAN) loss=F(@"Пропуски %llu   •   Поздние или дубли %llu",m.missing,m.late);
 caption(loss,14,345,white,12);
 caption(m.kind>=SnowScream?F(@"Вход %d бит × %d кан.    •    Отклонено пакетов %llu",m.input,m.channels,m.bad):@"Уровень измеряется перед CoreAudio",14,367,gray,11);
 if(m.kind>=SnowHTTP){
   if(m.kind>=SnowScream)
     caption(m.stamped?F(@"UDP в сокете  %.1f мс    •    пик %.1f мс",m.udpAge,m.udpPeak):@"UDP в сокете  —  нет метки времени",14,386,blue,11);
   if(m.fastUDP)
     caption(F(@"Старт 24 мс   •   Пропущено UDP %llu пак.   •   PCM %llu блок.",m.stalePackets,m.trimmedBlocks),14,405,m.stalePackets||m.trimmedBlocks?gold:gray,11);
   else caption(F(@"Старт %d мс   •   Ожиданий места в PCM %llu   •   пик %.1f мс",m.startMs,m.waits,m.waitPeak),14,405,gray,11);
   caption(F(@"AudioQueue ≈ %d мс   •   возвращено %llu кадров",m.aqMs,m.completed),14,424,green,11);
   caption(F(@"Ошибки вывода %llu%@",m.outputErrors,m.kind==SnowVBAN?F(@"   •   Заменено тишиной %llu пак.",m.concealed):@""),14,443,m.outputErrors||m.concealed?gold:gray,11);
 } else caption(@"ЦП приёмника 100 % = одно ядро    •    Буфер без очереди ЦАП",14,388,gray,11);
 if(m.kind){
   caption(F(@"Вход PCM     •    серии у предела %llu     •    импульсы %llu",m.clips[0],m.spikes[0]),14,464,m.warning&1?gold:gray,11);
   caption(F(@"До CoreAudio    •    серии у предела %llu     •    импульсы %llu",m.clips[1],m.spikes[1]),14,483,m.warning&2?gold:gray,11);
   NSString *hint=m.warning&8?@"Сбой вывода или нехватка данных":
      m.warning&4?@"Проверьте пропуски пакетов и буфер":
      m.warning&1?@"Возможное искажение на входе":
      m.warning&2?@"Возможное искажение перед CoreAudio":
      audio?@"За 5 с признаков искажений не обнаружено":@"Ожидание звука";
   caption(hint,14,503,m.warning?gold:gray,12);
 }
 #undef F
}
@end
