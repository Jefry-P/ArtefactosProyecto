import {createSystemAlerts} from './system';
import {capacitorNotifier} from './capacitorNotifier';
export const systemAlerts=createSystemAlerts(capacitorNotifier);
