import {Capacitor} from '@capacitor/core';
import {LocalNotifications} from '@capacitor/local-notifications';
import {createNotifier,type LocalNotificationsApi} from './notifierFactory';
// Static import on purpose: the plugin object must not travel through a Promise (see notifierFactory.ts).
// Cast: the real plugin type is wider than the small API this app uses.
export const capacitorNotifier=createNotifier(()=>Capacitor.getPlatform(),LocalNotifications as unknown as LocalNotificationsApi);
